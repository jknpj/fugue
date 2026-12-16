#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QtTest>
#include <chrono>
#include <cmath>
#include <cstring>
#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#endif
#include "tests/testmain.h"
#include "audio/clip.h"
#include "audio/midi.h"
#include "audio/mixer.h"

using namespace fugue::audio;
using fugue::ByteSpan;
using fugue::Bytes;

// moc does not see the build's FUGUE_HAVE_MIDI, so every slot always exists and skips itself when it does not apply.
#if FUGUE_HAVE_MIDI
#define NEEDS_MIDI()
#else
#define NEEDS_MIDI() QSKIP("built without FUGUE_MIDI")
#endif

namespace {
QString dataFile(const char* name) {
    return QString::fromUtf8(FUGUE_TEST_DATA_DIR) + "/midi/" + name;
}
Bytes readBytes(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return Bytes(b.begin(), b.end());
}
ByteSpan span(const Bytes& b) { return ByteSpan(b.data(), b.size()); }
std::string sf2() { return dataFile("test.sf2").toStdString(); }

// A Standard MIDI File, format 0, 480 ticks per quarter at 120 bpm (960 ticks per second).
// endTick (0 = right after the last event) places the end-of-track marker later: a rest the song ends on.
Bytes smf(const std::vector<std::pair<unsigned, std::vector<uint8_t>>>& events, unsigned endTick = 0) {
    Bytes trk = {0x00, 0xff, 0x51, 0x03, 0x07, 0xa1, 0x20};
    unsigned last = 0;
    for (const auto& e : events) {
        unsigned d = e.first - last;
        last = e.first;
        uint8_t v[5];
        int n = 0;
        v[n++] = d & 0x7f;
        while (d >>= 7) v[n++] = uint8_t((d & 0x7f) | 0x80);
        while (n) trk.push_back(v[--n]);
        trk.insert(trk.end(), e.second.begin(), e.second.end());
    }
    {
        unsigned d = endTick > last ? endTick - last : 0;
        uint8_t v[5];
        int n = 0;
        v[n++] = d & 0x7f;
        while (d >>= 7) v[n++] = uint8_t((d & 0x7f) | 0x80);
        while (n) trk.push_back(v[--n]);
    }
    trk.insert(trk.end(), {0xff, 0x2f, 0x00});
    Bytes o = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xe0, 'M', 'T', 'r', 'k'};
    for (int s = 24; s >= 0; s -= 8) o.push_back(uint8_t(trk.size() >> s));
    o.insert(o.end(), trk.begin(), trk.end());
    return o;
}
// One note of `program` on `channel`, 0.5 s.
Bytes oneNote(int program, int channel = 0, int key = 69) {
    return smf({{0, {uint8_t(0xc0 | channel), uint8_t(program)}},
                {0, {uint8_t(0x90 | channel), uint8_t(key), 100}},
                {480, {uint8_t(0x80 | channel), uint8_t(key), 0}}});
}

float peak(const std::vector<float>& v, size_t from, size_t to) {  // frames [from,to), left channel
    float p = 0;
    for (size_t i = from; i < to && i * 2 < v.size(); i++) p = std::max(p, std::abs(v[i * 2]));
    return p;
}
// Reads a Stream to its end (or `maxFrames`) in uneven chunks, like the mixer does.
std::vector<float> readAll(Stream& s, int rate, size_t maxFrames) {
    std::vector<float> all;
    std::vector<float> buf(2 * 1000);
    while (all.size() / 2 < maxFrames) {
        const size_t want = std::min<size_t>(1000, maxFrames - all.size() / 2);
        const size_t n = s.read(rate, want, buf.data());
        all.insert(all.end(), buf.begin(), buf.begin() + long(n) * 2);
        if (n < want) break;
    }
    return all;
}
}  // namespace

class AudioMidiTest : public QObject {
    Q_OBJECT
private slots:
    void cleanup() { resetMidiForTests(); }

    void refusedWhenBuiltWithoutMidi() {
        if (midiDecoder()) QSKIP("MIDI is built in");
        const Bytes note = readBytes(dataFile("note.mid"));
        QVERIFY(!note.empty());
        std::string err;
        bool unsupported = false;
        QVERIFY(!decode(span(note), &err, &unsupported));
        QVERIFY(unsupported);
        QVERIFY2(err.find("midi") != std::string::npos, err.c_str());
    }

    void refusedWithoutASoundfontAndAsksOnce() {
        NEEDS_MIDI();
        const Bytes note = readBytes(dataFile("note.mid"));
        QVERIFY(!note.empty());
        QVERIFY(midiDecoder());
        int asked = 0;
        setMidiSoundfontProvider([&](std::string* why) {
            asked++;
            *why = "test: none here";
            return std::string();
        });
        std::string err;
        bool unsupported = false;
        QVERIFY(!decode(span(note), &err, &unsupported));
        QVERIFY(unsupported);
        QVERIFY2(err.find("no soundfont") != std::string::npos, err.c_str());
        QVERIFY(!decode(span(note), &err, &unsupported));
        QVERIFY(unsupported);
        QCOMPARE(asked, 1);  // one-time: not retried per clip
        // No provider at all behaves the same.
        resetMidiForTests();
        QVERIFY(!decode(span(note), &err, &unsupported));
        QVERIFY(unsupported);
    }
    void unreadableSoundfontIsRefusedNotCrashed() {
        NEEDS_MIDI();
        const Bytes note = readBytes(dataFile("note.mid"));
        setMidiSoundfontProvider([](std::string*) { return dataFile("note.mid").toStdString(); });  // not a font
        std::string err;
        bool unsupported = false;
        QVERIFY(!decodeMidi(span(note), &err, &unsupported));
        QVERIFY(unsupported);
        QVERIFY2(err.find("no soundfont") != std::string::npos, err.c_str());
    }

    void shortNoteIsRenderedToPcm() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes note = readBytes(dataFile("note.mid"));
        std::string err;
        bool unsupported = true;
        auto c = decode(span(note), &err, &unsupported);
        QVERIFY2(c, err.c_str());
        QVERIFY(!unsupported);
        QVERIFY(!c->streamed());
        QCOMPARE(c->format, std::string("midi"));
        QCOMPARE(c->rate, kMidiRate);
        QCOMPARE(c->channels, 2);
        // 0.5 s note + the 100 ms release (chunked to 512 frames), not the 4 s tail cap.
        const size_t f = c->frames();
        QVERIFY2(f >= size_t(0.5 * kMidiRate), qPrintable(QString::number(f)));
        QVERIFY2(f <= size_t(0.75 * kMidiRate), qPrintable(QString::number(f)));
        const float p = peak(c->samples, 2000, 20000);
        QVERIFY2(p > 0.05f && p < 1.0f, qPrintable(QString::number(p)));
        // The pitch is the soundfont's A4: 441 Hz = about 132 positive-going zero crossings in 0.3 s.
        int crossings = 0;
        for (size_t i = 4000; i < 4000 + size_t(0.3 * kMidiRate); i++)
            if (c->samples[(i - 1) * 2] < 0.f && c->samples[i * 2] >= 0.f) crossings++;
        QVERIFY2(crossings >= 128 && crossings <= 137, qPrintable(QString::number(crossings)));
    }
    void prerenderedClipLoopsInTheMixer() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes note = readBytes(dataFile("note.mid"));
        auto c = decode(span(note));
        QVERIFY(c);
        Mixer m(48000);
        Cmd cmd;
        cmd.channel = 1;
        cmd.clip = c;
        cmd.volume = 1;
        cmd.repeat = kRepeatLoop;
        m.apply(cmd);
        std::vector<float> out(2 * 48000 * 4);
        for (size_t at = 0; at < 48000 * 4; at += 1024)
            m.render(out.data() + at * 2, std::min<size_t>(1024, 48000 * 4 - at));
        // The clip is ~0.6 s; seconds 3-4 are only sounding if it wrapped around.
        QVERIFY2(peak(out, 48000 * 3, 48000 * 4) > 0.05f, "a looped MIDI clip must keep sounding");
        QCOMPARE(m.active(), size_t(1));
    }

    void longFileStreamsAndEnds() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes lng = readBytes(dataFile("long.mid"));
        std::string err;
        auto c = decode(span(lng), &err);
        QVERIFY2(c, err.c_str());
        QVERIFY(c->streamed());
        QVERIFY(c->samples.empty());
        auto s = c->open(false);
        QVERIFY(s);
        const int rate = 48000;
        const std::vector<float> all = readAll(*s, rate, size_t(rate) * 60);
        const double secs = double(all.size() / 2) / rate;
        QVERIFY2(secs >= 40.5 && secs <= 41.0, qPrintable(QString::number(secs)));
        QVERIFY(peak(all, 2000, 20000) > 0.05f);                                   // the first note
        QVERIFY(peak(all, size_t(rate) * 5, size_t(rate) * 35) < 1e-4f);           // the silence between
        QVERIFY(peak(all, size_t(rate) * 40, size_t(rate) * 40 + 20000) > 0.05f);  // the last note
        std::vector<float> spare(200);
        QCOMPARE(s->read(rate, 100, spare.data()), size_t(0));  // over
    }
    void streamLoopsBackToTheStart() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes lng = readBytes(dataFile("long.mid"));
        auto c = decode(span(lng));
        QVERIFY(c && c->streamed());
        auto s = c->open(true);
        QVERIFY(s);
        const int rate = 48000;
        const size_t want = size_t(rate) * 44;
        std::vector<float> out(want * 2);
        size_t got = 0;
        while (got < want) {
            const size_t n = s->read(rate, std::min<size_t>(777, want - got), out.data() + got * 2);
            QVERIFY2(n > 0, "a looping stream never ends");
            got += n;
        }
        // One pass is ~40.6 s; the first note of the second pass sounds from there on.
        QVERIFY(peak(out, size_t(rate) * 41, size_t(rate) * 41 + 15000) > 0.05f);
        QVERIFY(peak(out, size_t(rate) * 5, size_t(rate) * 35) < 1e-4f);  // and the middle is still empty
    }
    void everyVoiceHasItsOwnSynthState() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes lng = readBytes(dataFile("long.mid"));
        auto c = decode(span(lng));
        QVERIFY(c && c->streamed());
        auto a = c->open(false), b = c->open(false);
        QVERIFY(a && b);
        std::vector<float> x(2 * 24000), y(2 * 24000), z(2 * 24000);
        QCOMPARE(a->read(48000, 24000, x.data()), size_t(24000));
        QCOMPARE(b->read(48000, 24000, y.data()), size_t(24000));
        QVERIFY2(x == y, "two voices of one file render identically, each from its own state");
        a.reset();  // closing one voice must not disturb the other
        QCOMPARE(b->read(48000, 24000, z.data()), size_t(24000));
    }

    void corruptAndEmptyFilesAreFailuresNotUnsupported() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        for (const char* name : {"corrupt.mid", "empty.mid"}) {
            const Bytes b = readBytes(dataFile(name));
            QVERIFY2(!b.empty(), name);
            std::string err;
            bool unsupported = true;
            QVERIFY2(!decode(span(b), &err, &unsupported), name);
            QVERIFY2(!unsupported, name);  // a corrupt file of a supported type is a failure, not "unsupported"
            QVERIFY2(!err.empty(), name);
        }
        // Truncated mid-event: whatever tml accepts must not crash.
        Bytes cut = readBytes(dataFile("note.mid"));
        cut.resize(30);
        std::string err;
        (void)decode(span(cut), &err);
    }

    // A looping pre-rendered clip wraps at the song's length, not after the release tail its one-shot rendering carries.
    void aLoopingClipWrapsExactlyAtTheSongLength() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const int rate = 48000;
        const Bytes note = readBytes(dataFile("note.mid"));  // A4 for 0.5 s; the font's release adds ~100 ms after that
        auto c = decode(span(note), nullptr, nullptr, rate);
        QVERIFY(c);
        QCOMPARE(c->loopFrames, size_t(0.5 * rate));
        QVERIFY2(c->frames() > c->loopFrames, "the one-shot keeps its tail");
        // One-shot: plays the whole clip, tail included.
        Mixer once(rate);
        Cmd cmd;
        cmd.channel = 1;
        cmd.clip = c;
        cmd.volume = 1;
        once.apply(cmd);
        std::vector<float> a(2 * size_t(rate));
        once.render(a.data(), size_t(rate));
        QVERIFY(peak(a, c->loopFrames + 200, c->loopFrames + 1500) > 0.01f);  // the release is audible
        // Looping: sample N+period equals sample N, so the period is exactly loopFrames.
        Mixer loop(rate);
        cmd.repeat = kRepeatLoop;
        loop.apply(cmd);
        std::vector<float> b(2 * size_t(rate) * 3);
        for (size_t at = 0; at < size_t(rate) * 3; at += 1000)
            loop.render(b.data() + at * 2, std::min<size_t>(1000, size_t(rate) * 3 - at));
        const size_t period = c->loopFrames;
        for (size_t i = 2000; i < 12000; i++)
            QVERIFY2(std::abs(b[i * 2] - b[(i + period) * 2]) < 1e-4f && std::abs(b[i * 2] - b[(i + 2 * period) * 2]) < 1e-4f,
                     qPrintable(QString::number(i)));
    }
    // ---- hostile input ---------------------------------------------------------------------------------------------
    // A ~30-byte file whose track says it is 2 GB long: upstream tml malloc'ed that before looking at the input.
    void absurdTrackLengthsAreRefusedWithoutCrashing() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        for (unsigned len : {0x7ffffff0u, 0x7fffffffu, 0x40000000u, 0xffffffffu, 0x80000000u, 0x00ffffffu}) {
            Bytes b = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xe0, 'M', 'T', 'r', 'k',
                       uint8_t(len >> 24), uint8_t(len >> 16), uint8_t(len >> 8), uint8_t(len),
                       0x00, 0x90, 0x45, 0x64, 0x83, 0x60, 0x80, 0x45, 0x00, 0x00, 0xff, 0x2f, 0x00};
            std::string err;
            bool unsupported = true;
            auto c = decode(span(b), &err, &unsupported);
            QVERIFY2(!c, qPrintable(QString::number(len, 16)));  // the track is not as long as it claims: dropped
            QVERIFY2(!unsupported && !err.empty(), qPrintable(QString::number(len, 16)));
        }
    }
    void truncatedTracksAndOddHeadersAreHandled() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes note = readBytes(dataFile("note.mid"));
        QVERIFY(note.size() > 30);
        for (size_t cut = 0; cut <= note.size(); cut++) {  // every prefix of a valid file: never a crash
            Bytes b(note.begin(), note.begin() + long(cut));
            std::string err;
            auto c = decode(span(b), &err);
            if (cut < note.size()) QVERIFY2(!c || c->frames() > 0, qPrintable(QString::number(cut)));
        }
        // Division 0 (a divide by zero in upstream), SMPTE timing, a header with no tracks at all.
        Bytes zeroDiv = note;
        zeroDiv[12] = zeroDiv[13] = 0;
        Bytes smpte = note;
        smpte[12] = 0xe7;
        Bytes noTracks = note;
        noTracks[10] = noTracks[11] = 0;
        for (const Bytes* b : {&zeroDiv, &smpte, &noTracks}) {
            std::string err;
            bool unsupported = true;
            QVERIFY(!decode(span(*b), &err, &unsupported));
            QVERIFY(!unsupported);
        }
        // Trailing junk and a lying track count (65535 tracks, one present).
        Bytes manyTracks = note;
        manyTracks[10] = manyTracks[11] = 0xff;
        std::string err;
        (void)decode(span(manyTracks), &err);
    }
    void oversizeAndImplausiblyLongFilesAreRefused() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        Bytes big(kMidiMaxFileBytes + 1, 0);
        std::memcpy(big.data(), "MThd", 4);
        std::string err;
        bool unsupported = true;
        QVERIFY(!decode(span(big), &err, &unsupported));
        QVERIFY2(err.find("too large") != std::string::npos, err.c_str());
        QVERIFY(!unsupported);
        // A note over 30 minutes in (tml drops single delays above ~1M ticks, so step there): the stream would render silence for that long.
        const Bytes late = smf({{0, {0xc0, 0}}, {0, {0x90, 69, 100}}, {900000u, {0xb0, 7, 100}}, {1800000u, {0x80, 69, 0}}});
        QVERIFY(!decode(span(late), &err, &unsupported));
        QVERIFY2(err.find("long") != std::string::npos, err.c_str());
        QVERIFY(!unsupported);
    }
    // 6000 events on one timestamp: applied a bounded number per read, the audio keeps flowing, the song still ends.
    void aTimestampBurstDoesNotStallAStream() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        std::vector<std::pair<unsigned, std::vector<uint8_t>>> ev = {{0, {0xc0, 0}}};
        for (int i = 0; i < 6000; i++) ev.push_back({0, {uint8_t(0x90 | (i % 16 == 9 ? 0 : i % 16)), uint8_t(40 + i % 40), 90}});
        for (int ch = 0; ch < 16; ch++) ev.push_back({480, {uint8_t(0xb0 | ch), 123, 0}});  // all notes off at 0.5 s
        ev.push_back({10 * 960, {0x90, 69, 100}});              // a note at 10 s: the file streams (> 8 s)
        ev.push_back({10 * 960 + 480, {0x80, 69, 0}});
        const Bytes b = smf(ev);
        auto c = decode(span(b));
        QVERIFY(c && c->streamed());
        auto s = c->open(false);
        QVERIFY(s);
        const int rate = 48000;
        std::vector<float> buf(2 * 1024);
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(s->read(rate, 1024, buf.data()), size_t(1024));  // full block despite 6000 due events
        QVERIFY2(timer.elapsed() < 1500, "applying the burst must not stall the first read");
        // The rest of the file plays out and ends near 10.6 s: carried-over events do not hang or end it early.
        size_t frames = 1024;
        for (;;) {
            const size_t n = s->read(rate, 1024, buf.data());
            frames += n;
            if (n < 1024) break;
            QVERIFY(frames < size_t(rate) * 60);
        }
        const double secs = double(frames) / rate;
        QVERIFY2(secs > 10.4 && secs < 11.5, qPrintable(QString::number(secs)));
    }

    // ---- soundfont availability --------------------------------------------------------------------------------------
    void aTransientFontFailureIsRetriedThenGivenUp() {
        NEEDS_MIDI();
        setMidiRetryBackoffForTests(0);  // no waiting between tries
        const Bytes note = readBytes(dataFile("note.mid"));
        int asked = 0, failFirst = 2;
        setMidiSoundfontProvider([&](std::string* why) {
            if (++asked <= failFirst) {
                *why = "disk full";
                return std::string();
            }
            return sf2();
        });
        std::string err;
        bool unsupported = false;
        QVERIFY(!decode(span(note), &err, &unsupported));
        QVERIFY(unsupported);
        QVERIFY(midiFontMayRetry());  // the Player must not cache this refusal
        QVERIFY(!decode(span(note), &err, &unsupported));
        QVERIFY(midiFontMayRetry());
        auto c = decode(span(note), &err, &unsupported);  // the third ask works
        QVERIFY2(c, err.c_str());
        QVERIFY(!midiFontMayRetry());
        QCOMPARE(asked, 3);
        // A font that never comes: bounded number of tries, then final.
        resetMidiForTests();
        setMidiRetryBackoffForTests(0);
        int asked2 = 0;
        setMidiSoundfontProvider([&](std::string* why) {
            asked2++;
            *why = "never";
            return std::string();
        });
        for (int i = 0; i < kFontRetryMaxTries + 4; i++) (void)decode(span(note), &err, &unsupported);
        QCOMPARE(asked2, kFontRetryMaxTries);
        QVERIFY(!midiFontMayRetry());
    }
    void prewarmLoadsTheFontOnceAheadOfTheFirstClip() {
        NEEDS_MIDI();
        int asked = 0;
        setMidiSoundfontProvider([&](std::string*) {
            asked++;
            return sf2();
        });
        midiPrewarm();
        QCOMPARE(asked, 1);
        const Bytes note = readBytes(dataFile("note.mid"));
        QVERIFY(decode(span(note)));
        QCOMPARE(asked, 1);
    }
    void preRenderedClipsUseTheRequestedOutputRate() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const Bytes note = readBytes(dataFile("note.mid"));
        auto c = decode(span(note), nullptr, nullptr, 48000);
        QVERIFY(c);
        QCOMPARE(c->rate, 48000);
        QVERIFY(c->frames() >= size_t(0.5 * 48000) && c->frames() <= size_t(0.75 * 48000));
        // A file past the pre-render cutoff streams instead; the cutoff is the documented constant.
        QVERIFY(kMidiPreRenderMaxMs <= 10000);
        QVERIFY(c->frames() * 2 * sizeof(float) < size_t(1) << 20);  // a note is well under 1 MB
    }
    // Calibration of kGainDb (prints, asserts nothing but sanity): with FUGUE_VG_DIR set, compares the loudness of vg's
    // MIDI instrument notes (rendered by the shipped font at the build's gain) with its Ogg instrument notes and
    // sound effects. Loudness = RMS in dBFS of the first 500 ms after the onset, which is what a hearer weighs in a note.
    void calibrateGainAgainstVgOgg() {
        NEEDS_MIDI();
        const QByteArray vg = qgetenv("FUGUE_VG_DIR");
        const QString font = QString::fromUtf8(FUGUE_QT_ROOT) + "/packaging/android/assets/midi/fugue-gm.sf3";
        if (vg.isEmpty() || !QFile::exists(font)) QSKIP("set FUGUE_VG_DIR to a vgstation13 checkout");
        setMidiSoundfontProvider([&](std::string*) { return font.toStdString(); });
        auto rmsDb = [](const std::vector<float>& s, int ch, int rate, double* peakOut) {
            const size_t n = std::min<size_t>(s.size() / size_t(ch), size_t(rate / 2));
            double acc = 0, pk = 0;
            for (size_t i = 0; i < n; i++) {
                double m = 0;
                for (int c = 0; c < ch; c++) m += s[i * size_t(ch) + size_t(c)];
                m /= ch;
                acc += m * m;
                pk = std::max(pk, std::abs(m));
            }
            if (peakOut) *peakOut = 20 * std::log10(std::max(pk, 1e-9));
            return n ? 10 * std::log10(std::max(acc / double(n), 1e-18)) : -120.0;
        };
        auto median = [](std::vector<double> v) {
            if (v.empty()) return 0.0;
            std::sort(v.begin(), v.end());
            return v[v.size() / 2];
        };
        const QString root = QString::fromUtf8(vg);
        auto group = [&](const QString& dir, const char* ext, bool recurse, int limit) {
            std::vector<double> rms, peaks, secs;
            QDirIterator it(root + "/" + dir, QStringList() << ext, QDir::Files,
                            recurse ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
            int n = 0, skipped = 0;
            while (it.hasNext() && n < limit) {
                const Bytes b = readBytes(it.next());
                std::string why;
                auto c = decode(span(b), &why, nullptr, 48000);
                if (!c || c->streamed() || c->samples.empty()) {
                    if (skipped++ < 2) qInfo("  skipped %s: %s%s", qPrintable(it.filePath()), why.c_str(), c ? (c->streamed() ? " (streamed!)" : " (empty)") : "");
                    continue;
                }
                double pk = 0;
                rms.push_back(rmsDb(c->samples, c->channels, c->rate, &pk));
                peaks.push_back(pk);
                secs.push_back(double(c->frames()) / c->rate);
                n++;
            }
            qInfo("%-34s n=%3d  median RMS(first 0.5 s) %6.1f dBFS   median peak %6.1f dBFS   median length %.2f s", qPrintable(dir + "/" + ext),
                  int(rms.size()), median(rms), median(peaks), median(secs));
            return median(rms);
        };
        for (const char* ins : {"accordion", "drum", "glockenspiel", "harmonica", "recorder", "saxophone", "trombone", "violin", "xylophone"})
            group(QString("sound/instruments/") + ins, "*.mid", false, 1000);
        const double midi = group("sound/instruments", "*.mid", true, 1000);
        const double piano = group("sound/instruments/piano", "*.ogg", false, 1000);
        const double guitar = group("sound/instruments/guitar", "*.ogg", false, 1000);
        const double sfx = group("sound/effects", "*.ogg", false, 300);
        const double items = group("sound/items", "*.ogg", false, 300);
        qInfo("MIDI instrument notes %.1f dB vs Ogg instruments (piano %.1f, guitar %.1f) = %+.1f dB; vs sound effects %.1f / items %.1f = %+.1f dB",
              midi, piano, guitar, midi - (piano + guitar) / 2, sfx, items, midi - (sfx + items) / 2);
        QVERIFY(midi < 0 && piano < 0);
    }
    // ---- the end-of-track marker -------------------------------------------------------------------------------------
    // vg's instrument notes carry an end marker 20 s after a 0.5 s note; a loop that ends on an intentional rest does too,
    // but only a second or so out. The first is not music and is trimmed; the second is part of the song and kept.
    void aShortRestAtTheEndIsKeptAndALoopedClipHonoursIt() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const int rate = 48000;
        // A4 for 0.5 s, then a 1 s rest (marker at 1.5 s).
        const Bytes rest = smf({{0, {0xc0, 0}}, {0, {0x90, 69, 100}}, {480, {0x80, 69, 0}}}, 1440);
        auto c = decode(span(rest), nullptr, nullptr, rate);
        QVERIFY(c && !c->streamed());
        QVERIFY2(c->frames() >= size_t(1.5 * rate), qPrintable(QString::number(c->frames())));
        QVERIFY(c->frames() < size_t(2.0 * rate));
        Mixer m(rate);
        Cmd cmd;
        cmd.channel = 1;
        cmd.clip = c;
        cmd.volume = 1;
        cmd.repeat = kRepeatLoop;
        m.apply(cmd);
        std::vector<float> out(2 * size_t(rate) * 4);
        for (size_t at = 0; at < size_t(rate) * 4; at += 1024)
            m.render(out.data() + at * 2, std::min<size_t>(1024, size_t(rate) * 4 - at));
        QVERIFY(peak(out, 4000, 20000) > 0.05f);                                            // the note
        QVERIFY2(peak(out, size_t(rate * 0.9), size_t(rate * 1.4)) < 1e-3f, "the rest is silent");
        // The second pass starts at the marker (1.5 s), not at the end of the note's ring-out.
        QVERIFY2(peak(out, size_t(rate * 1.5) + 2000, size_t(rate * 1.5) + 20000) > 0.05f, "the loop restarts on the marker");
    }
    void aMarkerFarPastTheLastNoteIsTrimmed() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const int rate = 48000;
        const Bytes far20 = smf({{0, {0xc0, 0}}, {0, {0x90, 69, 100}}, {480, {0x80, 69, 0}}}, 20 * 960);  // vg's 20 s marker
        auto c = decode(span(far20), nullptr, nullptr, rate);
        QVERIFY(c && !c->streamed());
        QVERIFY2(c->frames() < size_t(1.2 * rate), qPrintable(QString::number(c->frames())));
        // The boundary: 2.0 s after the last note is a rest, 2.2 s is not.
        const Bytes at2 = smf({{0, {0xc0, 0}}, {0, {0x90, 69, 100}}, {480, {0x80, 69, 0}}}, 480 + 1920);
        const Bytes at22 = smf({{0, {0xc0, 0}}, {0, {0x90, 69, 100}}, {480, {0x80, 69, 0}}}, 480 + 2112);
        auto kept = decode(span(at2), nullptr, nullptr, rate);
        auto cut = decode(span(at22), nullptr, nullptr, rate);
        QVERIFY(kept && cut);
        QVERIFY2(kept->frames() >= size_t(2.5 * rate), qPrintable(QString::number(kept->frames())));
        QVERIFY2(cut->frames() < size_t(1.2 * rate), qPrintable(QString::number(cut->frames())));
    }
    void aLongLoopedStreamRestartsOnTheKeptMarker() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        // A4 at 0 s and at 9 s (so the file streams), a 1 s rest after the last note: marker at 10.5 s.
        const Bytes b = smf({{0, {0xc0, 0}}, {0, {0x90, 69, 100}}, {480, {0x80, 69, 0}}, {9 * 960, {0x90, 69, 100}},
                             {9 * 960 + 480, {0x80, 69, 0}}},
                            10 * 960 + 480);
        auto c = decode(span(b));
        QVERIFY(c && c->streamed());
        auto s = c->open(true);
        const int rate = 48000;
        std::vector<float> out(2 * size_t(rate) * 12);
        size_t got = 0;
        while (got < size_t(rate) * 12) {
            const size_t n = s->read(rate, std::min<size_t>(1000, size_t(rate) * 12 - got), out.data() + got * 2);
            QVERIFY(n > 0);
            got += n;
        }
        // The first note of the second pass begins at 10.5 s, not after the last note's release (~10.1 s + ring).
        QVERIFY2(peak(out, size_t(rate * 10.05), size_t(rate * 10.45)) < 1e-3f, "the rest is silent");
        QVERIFY2(peak(out, size_t(rate * 10.5) + 1000, size_t(rate * 10.5) + 12000) > 0.05f, "the loop restarts on the marker");
    }

    // ---- sysex / meta lengths ----------------------------------------------------------------------------------------
    // tml advanced its read pointer by the length before comparing it to the end; a length of -1 stepped it back, and a
    // huge one made a pointer past the buffer. Patched; none of these may crash or hang.
    void sysexAndMetaLengthsAreCheckedBeforeTheyAreUsed() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        const std::vector<std::vector<uint8_t>> tails = {
            {0x00, 0xf0, 0xff, 0xff, 0xff, 0x7f},                    // sysex of ~268 MB with nothing after it
            {0x00, 0xf0, 0x80, 0x80, 0x80, 0x80, 0x01},              // an invalid (5-byte) variable length: -1
            {0x00, 0xf7, 0x05, 0x01},                                // escape sysex longer than the input
            {0x00, 0xff, 0x01, 0xff, 0xff, 0xff, 0x7f},              // a text meta event of ~268 MB
            {0x00, 0xff, 0x7f, 0x80, 0x80, 0x80, 0x80, 0x01},        // a sequencer-specific meta with an invalid length
            {0x00, 0xff, 0x2f, 0xff, 0xff, 0xff, 0x7f},              // end of track with a bad length
            {0x00, 0xf0, 0x00, 0x00, 0x90, 0x45, 0x64},              // an empty sysex followed by music: a valid file
        };
        for (const auto& tail : tails) {
            Bytes trk = {0x00, 0xc0, 0x00, 0x00, 0x90, 0x45, 0x64, 0x83, 0x60, 0x80, 0x45, 0x00};
            trk.insert(trk.end(), tail.begin(), tail.end());
            Bytes b = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xe0, 'M', 'T', 'r', 'k', 0, 0, 0, uint8_t(trk.size())};
            b.insert(b.end(), trk.begin(), trk.end());
            std::string err;
            bool unsupported = true;
            auto c = decode(span(b), &err, &unsupported);  // whether it is accepted is not the point: surviving it is
            QVERIFY2(c || !unsupported, err.c_str());
        }
    }
    // A big file of events: the message array grows by doubling (a patched upstream +1024 step copied it again and
    // again). 150k notes is about 600 KB of MIDI: it parses in well under a second.
    void aLargeFileParsesInLinearTime() {
        NEEDS_MIDI();
        setMidiSoundfontProvider([](std::string*) { return sf2(); });
        Bytes trk;
        for (int i = 0; i < 150000 && trk.size() < 700000; i++) {
            trk.insert(trk.end(), {0x00, 0x90, uint8_t(40 + i % 40), 0x40});
            if (i % 8 == 7) trk.insert(trk.end(), {0x01, 0x80, uint8_t(40 + i % 40), 0x00});
        }
        trk.insert(trk.end(), {0x00, 0xff, 0x2f, 0x00});
        Bytes b = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xe0, 'M', 'T', 'r', 'k'};
        for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(trk.size() >> s));
        b.insert(b.end(), trk.begin(), trk.end());
        QVERIFY(b.size() > 400000 && b.size() <= kMidiMaxFileBytes);
        QElapsedTimer t;
        t.start();
        std::string err;
        auto c = decode(span(b), &err);  // short in time (all at ~0 s) so it pre-renders: just parse + render a burst
        QVERIFY2(t.elapsed() < 20000, "parsing a big file must not be quadratic");
        (void)c;
    }
    // ---- desktop soundfont delivery ------------------------------------------------------------------------------------
    // The desktop application finds fugue-gm.sf3 next to itself through audio::findDesktopSoundfont (sessionworker.cpp calls
    // installDesktopMidiSoundfont with its own directory). The test runner has the font beside it the same way (CMake copies
    // it there), so this resolves it by the production path, not by a path of the test's own.
#ifndef __ANDROID__
    void theDesktopProviderFindsAndPlaysTheShippedFont() {
        NEEDS_MIDI();
        const std::string exeDir = QCoreApplication::applicationDirPath().toStdString();
        std::string why;
        const std::string path = findDesktopSoundfont(exeDir, &why);
        QVERIFY2(!path.empty(), why.c_str());
        const QFileInfo font(QString::fromStdString(path));
        QCOMPARE(font.fileName(), QString("fugue-gm.sf3"));
        QCOMPARE(font.absoluteDir().dirName(), QString("midi"));
        QVERIFY(font.size() > 3000000);
        for (const char* n : {"FluidR3Mono_License.md", "NOTICE.txt", "TinySoundFont-LICENSE.txt", "TinyMidiLoader-LICENSE.txt"})
            QVERIFY2(QFile::exists(font.absolutePath() + "/" + n), n);  // the notices travel with the font
        installDesktopMidiSoundfont(exeDir);  // exactly what the application does before its first sound
        std::string err;
        auto c = decode(span(oneNote(40)), &err);  // a violin note
        QVERIFY2(c, err.c_str());
        QVERIFY(peak(c->samples, 0, c->frames()) > 0.02f);
    }
    void theDesktopProviderFailsSafelyWhenTheFontIsMissing() {
        NEEDS_MIDI();
        const std::string nowhere = (QCoreApplication::applicationDirPath() + "/no-such-dir").toStdString();
        std::string why;
        QVERIFY(findDesktopSoundfont(nowhere, &why).empty());
        QVERIFY2(why.find("fugue-gm.sf3 not found") != std::string::npos, why.c_str());
        installDesktopMidiSoundfont(nowhere);
        std::string err;
        bool unsupported = false;
        QVERIFY(!decode(span(oneNote(40)), &err, &unsupported));  // silent, not a crash
        QVERIFY(unsupported);
        QVERIFY2(err.find("no soundfont") != std::string::npos, err.c_str());
    }
    void fugueSoundfontOverridesTheLookup() {
        NEEDS_MIDI();
        const QByteArray old = qgetenv("FUGUE_SOUNDFONT");
        qputenv("FUGUE_SOUNDFONT", QByteArray::fromStdString(sf2()));
        std::string why;
        // (the lookup normalises separators, so compare as paths)
        QCOMPARE(QDir::cleanPath(QString::fromStdString(findDesktopSoundfont("/nowhere", &why))),
                 QDir::cleanPath(QString::fromStdString(sf2())));
        qputenv("FUGUE_SOUNDFONT", "/no/such/file.sf3");  // an override that does not exist falls through to the usual places
        QVERIFY(findDesktopSoundfont("/nowhere", &why).empty());
        if (old.isNull()) qunsetenv("FUGUE_SOUNDFONT");
        else qputenv("FUGUE_SOUNDFONT", old);
    }
#endif
    // The shipped font with the programs vg plays (skipped where the font is not in the tree).
    void shippedSoundfontPlaysVgInstruments() {
        NEEDS_MIDI();
        const QString font = QString::fromUtf8(FUGUE_QT_ROOT) + "/packaging/android/assets/midi/fugue-gm.sf3";
        if (!QFile::exists(font)) QSKIP("shipped soundfont not in this tree");
        setMidiSoundfontProvider([&](std::string*) { return font.toStdString(); });
        struct P {
            int program;
            const char* name;
        };
        // glockenspiel, xylophone, accordion, harmonica, violin, trombone, alto sax, recorder, taiko (vg instrument notes)
        for (P p : {P{9, "glockenspiel"}, P{13, "xylophone"}, P{21, "accordion"}, P{22, "harmonica"}, P{40, "violin"},
                    P{57, "trombone"}, P{65, "saxophone"}, P{74, "recorder"}, P{116, "taiko"}}) {
            const Bytes b = oneNote(p.program, 0, p.program == 116 ? 45 : 60);
            std::string err;
            auto c = decode(span(b), &err);
            QVERIFY2(c, (std::string(p.name) + ": " + err).c_str());
            QVERIFY2(peak(c->samples, 0, c->frames()) > 0.02f, p.name);
        }
        const Bytes drums = smf({{0, {0x99, 38, 110}}, {240, {0x89, 38, 0}}});  // channel 10, snare
        auto d = decode(span(drums));
        QVERIFY(d);
        QVERIFY(peak(d->samples, 0, d->frames()) > 0.02f);
    }

    // Real vg files through the shipped font, when FUGUE_VG_DIR points at a vgstation13 checkout (skipped otherwise):
    // an instrument note renders to PCM, and the 4-minute Christmas lobby tune streams faster than real time.
    void vgFilesThroughTheShippedFont() {
        NEEDS_MIDI();
        const QByteArray vg = qgetenv("FUGUE_VG_DIR");
        const QString font = QString::fromUtf8(FUGUE_QT_ROOT) + "/packaging/android/assets/midi/fugue-gm.sf3";
        if (vg.isEmpty() || !QFile::exists(font)) QSKIP("set FUGUE_VG_DIR to a vgstation13 checkout");
        setMidiSoundfontProvider([&](std::string*) { return font.toStdString(); });
        auto residentMb = [] {
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS pmc{};
            K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc);
            return double(pmc.WorkingSetSize) / 1048576.0;
#else
            return 0.0;
#endif
        };
        const double before = residentMb();
        const Bytes note = readBytes(QString::fromUtf8(vg) + "/sound/instruments/violin/An3.mid");
        QVERIFY(!note.empty());
        std::string err;
        auto n = decode(span(note), &err);
        QVERIFY2(n, err.c_str());
        qInfo("violin An3.mid: %zu frames, peak %.3f; working set %.0f -> %.0f MB (soundfont loaded)", n->frames(),
              double(peak(n->samples, 0, n->frames())), before, residentMb());
        QVERIFY(peak(n->samples, 0, n->frames()) > 0.02f);
        const Bytes santa = readBytes(QString::fromUtf8(vg) + "/sound/music/xmas/scape_santa.mid");
        QVERIFY(!santa.empty());
        auto c = decode(span(santa), &err);
        QVERIFY2(c, err.c_str());
        QVERIFY(c->streamed());
        auto s = c->open(true);
        QVERIFY(s);
        const int rate = 48000;
        std::vector<float> buf(2 * 1024);
        double loudest = 0;
        size_t frames = 0;
        const auto t0 = std::chrono::steady_clock::now();
        while (frames < size_t(rate) * 60) {
            const size_t got = s->read(rate, 1024, buf.data());
            QVERIFY(got == 1024);
            for (size_t i = 0; i < got * 2; i++) loudest = std::max(loudest, double(std::abs(buf[i])));
            frames += got;
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        qInfo("scape_santa.mid: rendered 60 s of audio in %.2f s (%.0fx real time), peak %.2f, working set %.0f MB", secs,
              60.0 / secs, loudest, residentMb());
        QVERIFY2(loudest > 0.05, "the lobby tune must sound");
        QVERIFY2(secs < 30.0, "streaming must be faster than real time");
    }};

FUGUE_TEST_GUILESS_MAIN(AudioMidiTest)
#include "audio_midi_test.moc"
