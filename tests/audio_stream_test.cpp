#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QtTest>
#include <chrono>
#include <cmath>
#include <cstring>
#include "tests/testmain.h"
#include "audio/clip.h"
#include "audio/mixer.h"
#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#endif

// Long Ogg (and MP3, see audio_mp3_test.cpp) files are streamed: the clip holds the file bytes and each voice decodes its way
// through them (audio/pcmstream.h), resampled to the rate the mixer asks for. Short files stay decoded, cached PCM clips.
using namespace fugue::audio;
using fugue::ByteSpan;
using fugue::Bytes;

namespace {
QString dataFile(const char* name) { return QString::fromUtf8(FUGUE_TEST_DATA_DIR) + "/ogg/" + name; }
Bytes readBytes(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return Bytes(b.begin(), b.end());
}
ByteSpan span(const Bytes& b) { return ByteSpan(b.data(), b.size()); }
double residentMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc);
    return double(pmc.WorkingSetSize) / 1048576.0;
#else
    return 0.0;
#endif
}
float peak(const std::vector<float>& v, size_t fromFrame, size_t toFrame, int channel = 0) {
    float p = 0;
    for (size_t i = fromFrame; i < toFrame && i * 2 + 1 < v.size(); i++) p = std::max(p, std::abs(v[i * 2 + size_t(channel)]));
    return p;
}
int crossings(const std::vector<float>& v, size_t fromFrame, size_t toFrame) {  // positive-going zero crossings, left channel
    int n = 0;
    for (size_t i = std::max<size_t>(fromFrame, 1); i < toFrame && i * 2 < v.size(); i++)
        if (v[(i - 1) * 2] < 0.f && v[i * 2] >= 0.f) n++;
    return n;
}
// Reads a Stream to its end (or `maxFrames`) in uneven chunks, like the mixer does.
std::vector<float> readAll(Stream& s, int rate, size_t maxFrames, bool* shortRead = nullptr) {
    std::vector<float> all, buf(2 * 1021);
    while (all.size() / 2 < maxFrames) {
        const size_t want = std::min<size_t>(1021, maxFrames - all.size() / 2);
        const size_t n = s.read(rate, want, buf.data());
        all.insert(all.end(), buf.begin(), buf.begin() + long(n) * 2);
        if (n < want) {
            if (shortRead) *shortRead = true;
            break;
        }
    }
    return all;
}
}  // namespace

class AudioStreamTest : public QObject {
    Q_OBJECT
private slots:
    void aShortOggStaysADecodedClip() {
        const Bytes b = readBytes(dataFile("tone_short.ogg"));
        QVERIFY(!b.empty());
        std::string err;
        auto c = decode(span(b), &err);
        QVERIFY2(c, err.c_str());
        QVERIFY(!c->streamed());
        QCOMPARE(c->rate, 44100);
        QCOMPARE(c->channels, 2);
        QVERIFY2(c->frames() > 43000 && c->frames() < 46000, qPrintable(QString::number(c->frames())));
    }
    void aLongOggIsAStreamThatHoldsOnlyTheFileBytes() {
        const Bytes b = readBytes(dataFile("chirp_long.ogg"));
        QVERIFY(!b.empty());
        std::string err;
        auto c = decode(span(b), &err);
        QVERIFY2(c, err.c_str());
        QVERIFY(c->streamed());
        QVERIFY(c->samples.empty());
        QCOMPARE(c->sourceBytes, b.size());  // the clip cache is charged the file, not 20 s of float
        QCOMPARE(c->rate, 0);                // "the mixer's own": the stream resamples
        QCOMPARE(c->format, std::string("ogg"));
        auto s = c->open(false);
        QVERIFY(s);
        const int rate = 48000;  // the file is 44.1 kHz
        bool ended = false;
        const std::vector<float> all = readAll(*s, rate, size_t(rate) * 40, &ended);
        QVERIFY2(ended, "a non-looping stream ends");
        const double secs = double(all.size() / 2) / rate;
        QVERIFY2(secs > 19.9 && secs < 20.1, qPrintable(QString::number(secs)));
        QVERIFY(peak(all, 0, all.size() / 2) > 0.4f);
        // The chirp is 200 Hz + 90 Hz/s, so 0.4..0.5 s is ~240 Hz: about 24 crossings in 0.1 s, at the right pitch after the
        // 44.1 -> 48 kHz resampling. The right channel is half the left.
        const int c1 = crossings(all, size_t(rate * 0.40), size_t(rate * 0.50));
        QVERIFY2(c1 >= 22 && c1 <= 27, qPrintable(QString::number(c1)));
        const float l = peak(all, size_t(rate * 5), size_t(rate * 6), 0), r = peak(all, size_t(rate * 5), size_t(rate * 6), 1);
        QVERIFY2(std::abs(r / l - 0.5f) < 0.05f, qPrintable(QString::number(double(r / l))));
        // Over: more reads return nothing.
        std::vector<float> spare(200);
        QCOMPARE(s->read(rate, 100, spare.data()), size_t(0));
    }
    void aMonoLowRateStreamComesOutStereoAtTheAskedRate() {
        const Bytes b = readBytes(dataFile("tone_mono_long.ogg"));
        std::string err;
        auto c = decode(span(b), &err);
        QVERIFY2(c && c->streamed(), err.c_str());
        auto s = c->open(false);
        QVERIFY(s);
        const int rate = 48000;  // 22.05 kHz mono -> 48 kHz stereo
        const std::vector<float> all = readAll(*s, rate, size_t(rate) * 30);
        const double secs = double(all.size() / 2) / rate;
        QVERIFY2(secs > 14.9 && secs < 15.1, qPrintable(QString::number(secs)));
        for (size_t i = 1000; i < 3000; i++) QVERIFY(all[i * 2] == all[i * 2 + 1]);  // mono is both channels
        const int cr = crossings(all, size_t(rate), size_t(rate * 1.2));  // 330 Hz: 66 crossings in 0.2 s
        QVERIFY2(cr >= 63 && cr <= 69, qPrintable(QString::number(cr)));
        // The rate asked for is the rate of the frames returned: the file's 330 Hz is 330 Hz at 24 kHz too (the mixer scales the
        // rate it asks for to move the pitch, Mixer::renderStream), so 0.1 s is 2400 frames and ~33 crossings.
        auto s2 = c->open(false);
        std::vector<float> slow(2 * size_t(24000));
        QCOMPARE(s2->read(24000, 24000, slow.data()), size_t(24000));
        const int cs = crossings(slow, 2400, 4800);
        QVERIFY2(cs >= 31 && cs <= 35, qPrintable(QString::number(cs)));
    }    void aLoopingStreamNeverEndsAndRestartsSeamlessly() {
        const Bytes b = readBytes(dataFile("chirp_long.ogg"));
        auto c = decode(span(b));
        QVERIFY(c && c->streamed());
        auto s = c->open(true);
        QVERIFY(s);
        const int rate = 48000;
        const size_t want = size_t(rate) * 45;  // two and a quarter passes
        std::vector<float> out(want * 2);
        size_t got = 0;
        while (got < want) {
            const size_t n = s->read(rate, std::min<size_t>(997, want - got), out.data() + got * 2);
            QVERIFY2(n > 0, "a looping stream never ends");
            got += n;
        }
        // The chirp starts over at 20 s, and the first second after the wrap looks like the first second of the file.
        const size_t pass = size_t(rate) * 20;
        double diff = 0, ref = 0;
        for (size_t i = 0; i < size_t(rate); i++) {
            diff += std::abs(out[(pass + i) * 2] - out[i * 2]);
            ref += std::abs(out[i * 2]);
        }
        QVERIFY2(diff / ref < 0.1, qPrintable(QString::number(diff / ref)));
        QVERIFY(peak(out, pass + 100, pass + 20000) > 0.3f);
    }
    void aStreamedClipPlaysAndLoopsInTheMixer() {
        const Bytes b = readBytes(dataFile("chirp_long.ogg"));
        auto c = decode(span(b));
        QVERIFY(c && c->streamed());
        for (int loop = 0; loop < 2; loop++) {
            Mixer m(48000);
            Cmd cmd;
            cmd.channel = 1;
            cmd.clip = c;
            cmd.volume = 1;
            cmd.repeat = loop ? kRepeatLoop : 0;
            m.apply(cmd);
            std::vector<float> out(2 * 1024);
            size_t frames = 0;
            while (frames < size_t(48000) * 22) {
                m.render(out.data(), 1024);
                frames += 1024;
            }
            if (loop) QCOMPARE(m.active(), size_t(1));  // still going after 22 s: wrapped
            else QCOMPARE(m.active(), size_t(0));       // a 20 s song is over
        }
    }

    void corruptAndTruncatedFilesAreFailuresOrShortStreams() {
        std::string err;
        bool unsupported = true;
        Bytes junk(5000);
        for (size_t i = 0; i < junk.size(); i++) junk[i] = uint8_t(i * 2654435761u >> 11);
        std::memcpy(junk.data(), "OggS", 4);
        QVERIFY(!decode(span(junk), &err, &unsupported));
        QVERIFY(!unsupported);
        const Bytes full = readBytes(dataFile("chirp_long.ogg"));
        // Every prefix at a stride: never a crash, and a clip that opens never plays more than the file has.
        for (size_t n = 0; n < full.size(); n += 1777) {
            Bytes cut(full.begin(), full.begin() + long(n));
            auto c = decode(span(cut), &err);
            if (c && c->streamed())
                if (auto s = c->open(false)) (void)readAll(*s, 48000, size_t(48000) * 30);
        }
        // Damage in the middle of a long file: the stream plays what decodes and ends; it must not crash or loop forever.
        Bytes damaged = full;
        for (size_t i = full.size() / 3; i < full.size() / 3 + 400; i++) damaged[i] ^= 0xa5;
        auto c = decode(span(damaged), &err);
        QVERIFY2(c, err.c_str());
        if (c->streamed()) {
            auto s = c->open(true);  // even looping
            QVERIFY(s);
            std::vector<float> buf(2 * 1024);
            for (int i = 0; i < 2000; i++) {
                const size_t n = s->read(48000, 1024, buf.data());
                if (n == 0) break;  // a looping stream whose decode keeps failing ends instead of spinning
            }
        }
    }
    void oversizeInputsAreRefusedBeforeParsing() {
        Bytes big(kOggMaxFileBytes + 1, 0);
        std::memcpy(big.data(), "OggS", 4);
        std::string err;
        bool unsupported = true;
        QVERIFY(!decode(span(big), &err, &unsupported));
        QVERIFY2(err.find("too large") != std::string::npos, err.c_str());
        QVERIFY(!unsupported);
    }

    // The real vg songs (FUGUE_VG_DIR = a vgstation13 checkout; skipped otherwise): every file under sound/music decodes or
    // streams, two of them are MP3 data named .ogg, and the numbers behind the design are printed.
    void vgMusicStreamsWithBoundedMemory() {
        const QByteArray vg = qgetenv("FUGUE_VG_DIR");
        if (vg.isEmpty()) QSKIP("set FUGUE_VG_DIR to a vgstation13 checkout");
        int files = 0, streamed = 0, mp3 = 0;
        double wholeMb = 0, streamMb = 0, decodeMsMax = 0, decodeMsTotal = 0, rtfMin = 1e9, openMsMax = 0;
        QDirIterator it(QString::fromUtf8(vg) + "/sound/music", QStringList() << "*.ogg", QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const Bytes b = readBytes(path);
            QElapsedTimer t;
            t.start();
            std::string err;
            auto c = decode(span(b), &err);
            const double ms = double(t.nsecsElapsed()) / 1e6;
            QVERIFY2(c, qPrintable(path + ": " + QString::fromStdString(err)));
            files++;
            decodeMsMax = std::max(decodeMsMax, ms);
            decodeMsTotal += ms;
            if (c->format == "mp3") mp3++;
            if (c->streamed()) {
                streamed++;
                streamMb += double(b.size()) / 1048576.0;
                QElapsedTimer ot;
                ot.start();
                auto s = c->open(false);  // runs inside Mixer::apply, under the mixer lock: what the output thread can wait for
                openMsMax = std::max(openMsMax, double(ot.nsecsElapsed()) / 1e6);
                QVERIFY2(s, qPrintable(path));
                std::vector<float> buf(2 * 1024);
                QElapsedTimer rt;
                rt.start();
                size_t frames = 0;
                float pk = 0;
                while (frames < size_t(48000) * 20) {  // the first 20 s of each song
                    const size_t n = s->read(48000, 1024, buf.data());
                    if (n == 0) break;
                    for (size_t i = 0; i < n * 2; i++) pk = std::max(pk, std::abs(buf[i]));
                    frames += n;
                }
                const double secs = double(rt.nsecsElapsed()) / 1e9;
                if (frames > 0) rtfMin = std::min(rtfMin, double(frames) / 48000.0 / std::max(secs, 1e-9));
                QVERIFY2(frames > 48000 && pk > 0.01f, qPrintable(path));
            } else {
                wholeMb += double(c->samples.size()) * 4.0 / 1048576.0;
                QVERIFY2(c->frames() > 0, qPrintable(path));
            }
        }
        QVERIFY(files >= 40);
        QVERIFY2(mp3 >= 2, "battle_against_a_machine and imbossible are MP3 data named .ogg");
        qInfo("sound/music: %d files (%d streamed, %d MP3-in-.ogg); decode() per file: max %.0f ms, mean %.1f ms; decoded whole: %.0f MB of "
              "float; streamed files cost their bytes: %.0f MB; starting a voice (open) max %.1f ms; slowest stream renders %.0fx real time",
              files, streamed, mp3, decodeMsMax, decodeMsTotal / files, wholeMb, streamMb, openMsMax, rtfMin);
    }
    // One song through the mixer: working set stays flat while it plays (the old path held ~100 MB of float for a 7 MB file).
    void aSongInTheMixerKeepsMemoryFlat() {
        const QByteArray vg = qgetenv("FUGUE_VG_DIR");
        if (vg.isEmpty()) QSKIP("set FUGUE_VG_DIR to a vgstation13 checkout");
        const QString path = QString::fromUtf8(vg) + "/sound/music/imbossible.ogg";  // MP3 data
        const QString oggPath = QString::fromUtf8(vg) + "/sound/music/login/street_cleaner_robocop.ogg";  // a 6.9 MB Ogg
        for (const QString& p : {path, oggPath}) {
            const Bytes b = readBytes(p);
            QVERIFY2(!b.empty(), qPrintable(p));
            const double before = residentMb();
            auto c = decode(span(b));
            QVERIFY(c && c->streamed());
            Mixer m(48000);
            Cmd cmd;
            cmd.channel = 1;
            cmd.clip = c;
            cmd.volume = 1;
            cmd.repeat = kRepeatLoop;
            m.apply(cmd);
            std::vector<float> out(2 * 1024);
            QElapsedTimer t;
            t.start();
            for (int i = 0; i < 48 * 60; i++) m.render(out.data(), 1024);  // ~1 s of audio per 47 renders: 60 s
            const double ms = double(t.nsecsElapsed()) / 1e6;
            const double after = residentMb();
            qInfo("%s (%lld bytes): 60 s through the mixer in %.0f ms (%.0fx real time), working set %.0f -> %.0f MB", qPrintable(QFileInfo(p).fileName()),
                  static_cast<long long>(b.size()), ms, 60000.0 / ms, before, after);
            // What the old whole-file decode would have held for this song: its length at the file's rate, stereo float.
            double wholeMb = 0;
            {
                auto full = c->open(false);
                std::vector<float> chunk(2 * 4096);
                size_t frames = 0;
                for (size_t n; (n = full->read(44100, 4096, chunk.data())) > 0;) frames += n;
                wholeMb = double(frames) * 2 * sizeof(float) / 1048576.0;
                qInfo("  ... %s is %.0f s long: decoded whole it would hold ~%.0f MB of float (streamed: the %.1f MB file)", qPrintable(QFileInfo(p).fileName()),
                      double(frames) / 44100.0, wholeMb, double(b.size()) / 1048576.0);
            }
            QVERIFY2(after - before < 25.0, "streaming a song must not hold its decoded audio");
        }
    }
};

FUGUE_TEST_GUILESS_MAIN(AudioStreamTest)
#include "audio_stream_test.moc"
