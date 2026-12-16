#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QtTest>
#include <cmath>
#include "tests/testmain.h"
#include "audio/clip.h"

using namespace fugue::audio;
using fugue::ByteSpan;
using fugue::Bytes;

// moc does not see the build's FUGUE_HAVE_MP3, so every slot always exists and skips itself when it does not apply.
#if FUGUE_HAVE_MP3
#define NEEDS_MP3()
#else
#define NEEDS_MP3() QSKIP("built without FUGUE_MP3")
#endif

namespace {
QString dataFile(const char* name) { return QString::fromUtf8(FUGUE_TEST_DATA_DIR) + "/mp3/" + name; }
Bytes readBytes(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return Bytes(b.begin(), b.end());
}
ByteSpan span(const Bytes& b) { return ByteSpan(b.data(), b.size()); }
float peak(const Clip& c, size_t fromFrame, size_t toFrame) {
    float p = 0;
    for (size_t i = fromFrame; i < toFrame && i < c.frames(); i++) p = std::max(p, std::abs(c.samples[i * size_t(c.channels)]));
    return p;
}
}  // namespace

class AudioMp3Test : public QObject {
    Q_OBJECT
private slots:
    void init() { fugue::audio::setStreamThresholdForTests(size_t(1) << 20); }  // so that a 41 s test file streams
    void cleanup() { fugue::audio::setStreamThresholdForTests(0); }
    void refusedWhenBuiltWithoutMp3() {
        if (mp3Decoder()) QSKIP("MP3 is built in");
        const Bytes b = readBytes(dataFile("tone.mp3"));
        QVERIFY(!b.empty());
        std::string err;
        bool unsupported = false;
        QVERIFY(!decode(span(b), &err, &unsupported));
        QVERIFY(unsupported);
        QVERIFY2(err.find("mp3") != std::string::npos, err.c_str());
    }

    void containersAreRecognised() {
        for (const char* name : {"tone.mp3", "tone_mono.mp3", "tone_id3.mp3"}) {
            const Bytes b = readBytes(dataFile(name));
            QVERIFY2(!b.empty(), name);
            QCOMPARE(sniff(span(b)), std::string("mp3"));
        }
        // Not every 0xff 0xe_ pair is MPEG audio: version 01 and layer 00 are reserved.
        const Bytes reservedVersion = {0xff, 0xe8, 0x90, 0x00, 0, 0, 0, 0};
        const Bytes reservedLayer = {0xff, 0xe1, 0x90, 0x00, 0, 0, 0, 0};
        QCOMPARE(sniff(span(reservedVersion)), std::string());
        QCOMPARE(sniff(span(reservedLayer)), std::string());
    }
    // 0xff 0xe_ / 0xff 0xf_ is not enough: AAC ADTS streams, files with a reserved bitrate or sample-rate index, and plain
    // binaries that happen to start that way must not be taken for MP3.
    void binariesThatLookLikeMp3ButAreNotAreNotSniffedAsMp3() {
        const std::vector<Bytes> notMp3 = {
            {0xff, 0xf1, 0x50, 0x80, 0x02, 0x1f, 0xfc},  // AAC ADTS (MPEG-4): layer bits 00
            {0xff, 0xf9, 0x50, 0x80, 0x02, 0x1f, 0xfc},  // AAC ADTS (MPEG-2)
            {0xff, 0xfb, 0xf0, 0x00, 0x00, 0x00},        // bitrate index 1111 is reserved
            {0xff, 0xfb, 0x9c, 0x00, 0x00, 0x00},        // sample-rate index 11 is reserved
            {0xff, 0xe0, 0x90, 0x00, 0x00, 0x00},        // layer 00
            {0xff, 0xe8, 0x90, 0x00, 0x00, 0x00},        // version 01
            {0xff, 0xfa},                                // too short to be a frame header
        };
        for (const Bytes& b : notMp3) QVERIFY2(sniff(span(b)).empty(), qPrintable(QString::number(b[1], 16)));
        const Bytes ok = {0xff, 0xfb, 0x90, 0x00, 0, 0, 0, 0};  // MPEG-1 layer III, 128 kbit/s, 44.1 kHz
        QCOMPARE(sniff(span(ok)), std::string("mp3"));
        const Bytes freeFormat = {0xff, 0xfb, 0x00, 0x00, 0, 0, 0, 0};  // bitrate index 0 (free format) is legal
        QCOMPARE(sniff(span(freeFormat)), std::string("mp3"));
        // A refused one is "unsupported / unrecognised", whatever the build.
        std::string err;
        bool unsupported = false;
        Bytes adts = notMp3[0];
        adts.resize(2000, 0x55);
        QVERIFY(!decode(span(adts), &err, &unsupported));
        QVERIFY(unsupported);
    }
    void stereoToneDecodesToPcm() {
        NEEDS_MP3();
        const Bytes b = readBytes(dataFile("tone.mp3"));
        std::string err;
        bool unsupported = true;
        auto c = decode(span(b), &err, &unsupported);
        QVERIFY2(c, err.c_str());
        QVERIFY(!unsupported);
        QCOMPARE(c->format, std::string("mp3"));
        QCOMPARE(c->rate, 44100);
        QCOMPARE(c->channels, 2);
        QVERIFY(!c->streamed());
        // 1.0 s of tone plus the encoder/decoder delay and the padding of the last frame (whole 1152-sample frames).
        QVERIFY2(c->frames() >= 44100 && c->frames() <= 48500, qPrintable(QString::number(c->frames())));
        const float p = peak(*c, 8000, 40000);
        QVERIFY2(p > 0.35f && p < 0.7f, qPrintable(QString::number(p)));
        // 440 Hz: about 132 positive-going zero crossings in 0.3 s.
        int crossings = 0;
        for (size_t i = 10000; i < 10000 + size_t(0.3 * 44100); i++)
            if (c->samples[(i - 1) * 2] < 0.f && c->samples[i * 2] >= 0.f) crossings++;
        QVERIFY2(crossings >= 128 && crossings <= 137, qPrintable(QString::number(crossings)));
    }
    void monoLowRateToneDecodes() {
        NEEDS_MP3();
        const Bytes b = readBytes(dataFile("tone_mono.mp3"));
        std::string err;
        auto c = decode(span(b), &err);
        QVERIFY2(c, err.c_str());
        QCOMPARE(c->rate, 22050);
        QCOMPARE(c->channels, 1);
        QVERIFY2(c->frames() >= 11025 && c->frames() <= 13500, qPrintable(QString::number(c->frames())));
        QVERIFY(peak(*c, 3000, 9000) > 0.3f);
    }
    void anId3TagIsSkipped() {
        NEEDS_MP3();
        const Bytes plain = readBytes(dataFile("tone.mp3")), tagged = readBytes(dataFile("tone_id3.mp3"));
        QVERIFY(tagged.size() > plain.size());
        std::string err;
        auto a = decode(span(plain), &err), b = decode(span(tagged), &err);
        QVERIFY2(a && b, err.c_str());
        QCOMPARE(b->frames(), a->frames());
        QVERIFY2(a->samples == b->samples, "the tag must not change a single sample");
    }

    void truncatedAndCorruptFilesAreHandled() {
        NEEDS_MP3();
        const Bytes full = readBytes(dataFile("tone.mp3"));
        std::string err;
        auto whole = decode(span(full), &err);
        QVERIFY2(whole, err.c_str());
        // Half a file: the frames that are there decode, and there are fewer of them.
        Bytes half(full.begin(), full.begin() + long(full.size() / 2));
        auto part = decode(span(half), &err);
        QVERIFY2(part, err.c_str());
        QVERIFY(part->frames() > 4000 && part->frames() < whole->frames());
        // A few bytes, or garbage behind a valid-looking header, is a failure and not "unsupported".
        for (size_t n : {size_t(4), size_t(10), size_t(100)}) {
            Bytes b(full.begin(), full.begin() + long(n));
            bool unsupported = true;
            QVERIFY2(!decode(span(b), &err, &unsupported), qPrintable(QString::number(n)));
            QVERIFY2(!unsupported, qPrintable(QString::number(n)));
        }
        Bytes junk(20000);
        for (size_t i = 0; i < junk.size(); i++) junk[i] = uint8_t(i * 2654435761u >> 13);
        junk[0] = 0xff;
        junk[1] = 0xfb;
        junk[2] = 0x90;
        junk[3] = 0x64;
        bool unsupported = true;
        QVERIFY(!decode(span(junk), &err, &unsupported));
        QVERIFY(!unsupported);
        Bytes tagOnly = readBytes(dataFile("tone_id3.mp3"));
        tagOnly.resize(tagOnly.size() - full.size());  // just the ID3 tag, no audio
        QVERIFY(!decode(span(tagOnly), &err, &unsupported));
        QVERIFY(!unsupported);
        // Every prefix of the file, at an odd stride: never a crash.
        for (size_t n = 0; n < full.size(); n += 97) {
            Bytes b(full.begin(), full.begin() + long(n));
            (void)decode(span(b), &err);
        }
        // One flipped byte in every 64: still no crash, whatever it decodes to.
        Bytes flipped = full;
        for (size_t i = 200; i < flipped.size(); i += 64) flipped[i] ^= 0x5a;
        (void)decode(span(flipped), &err);
    }
    // Long MP3s are streamed (not refused): the clip keeps the file bytes, and a voice decodes its way through them.
    void aLongMp3IsAStreamThatPlaysToTheEnd() {
        NEEDS_MP3();
        const Bytes tone = readBytes(dataFile("tone.mp3"));
        Bytes longer;  // 40 concatenated streams = ~41 s: past kStreamAboveSeconds
        for (int i = 0; i < 40; i++) longer.insert(longer.end(), tone.begin(), tone.end());
        std::string err;
        auto c = decode(span(longer), &err);
        QVERIFY2(c, err.c_str());
        QVERIFY(c->streamed());
        QVERIFY(c->samples.empty());
        QCOMPARE(c->sourceBytes, longer.size());
        QCOMPARE(c->format, std::string("mp3"));
        auto s = c->open(false);
        QVERIFY(s);
        const int rate = 48000;  // the file is 44.1 kHz
        std::vector<float> all, buf(2 * 1000);
        for (;;) {
            const size_t n = s->read(rate, 1000, buf.data());
            all.insert(all.end(), buf.begin(), buf.begin() + long(n) * 2);
            if (n < 1000) break;
        }
        const double secs = double(all.size() / 2) / rate;
        QVERIFY2(secs > 40.0 && secs < 44.0, qPrintable(QString::number(secs)));
        // 440 Hz after resampling to 48 kHz: ~132 crossings in 0.3 s, in the second concatenated copy too.
        for (double from : {0.3, 20.3}) {
            int cr = 0;
            for (size_t i = size_t(rate * from); i < size_t(rate * (from + 0.3)); i++)
                if (all[(i - 1) * 2] < 0.f && all[i * 2] >= 0.f) cr++;
            QVERIFY2(cr >= 128 && cr <= 137, qPrintable(QString::number(cr)));
        }
        // Looping: never short, however long it is read.
        auto loop = c->open(true);
        for (int i = 0; i < 3 * 41 * 48; i++) QVERIFY2(loop->read(rate, 1000, buf.data()) == 1000, "a looping stream never ends");
    }
    // vg's two lobby songs battle_against_a_machine and imbossible are MP3 data in .ogg files (~2.5 MB): the container is found
    // by content, so they must reach this decoder, and a 2.5 MB file must be accepted (the old 1 MB cap refused them).
    void mp3DataInAFileNamedOggPlays() {
        NEEDS_MP3();
        const Bytes tone = readBytes(dataFile("tone.mp3"));
        Bytes song;
        while (song.size() < size_t(2.5 * 1048576)) song.insert(song.end(), tone.begin(), tone.end());  // ~155 s, 2.5 MB
        QCOMPARE(sniff(span(song)), std::string("mp3"));  // an ".ogg" name does not matter: only bytes are looked at
        std::string err;
        bool unsupported = true;
        auto c = decode(span(song), &err, &unsupported);
        QVERIFY2(c, err.c_str());
        QVERIFY(c->streamed());
        auto s = c->open(false);
        std::vector<float> buf(2 * 4096);
        QVERIFY(s->read(48000, 4096, buf.data()) == 4096);
    }
    void sizeAndHostileInputAreBounded() {
        NEEDS_MP3();
        std::string err;
        bool unsupported = true;
        Bytes huge(kMp3MaxFileBytes + 1, 0);
        huge[0] = 0xff;
        huge[1] = 0xfb;
        QVERIFY(!decode(span(huge), &err, &unsupported));
        QVERIFY2(err.find("too large") != std::string::npos, err.c_str());
        QVERIFY(!unsupported);
        // A big file of nothing that decodes: refused quickly, not scanned forever.
        Bytes nothing(size_t(8) << 20, 0x41);
        nothing[0] = 0xff;
        nothing[1] = 0xfb;
        nothing[2] = 0x90;
        nothing[3] = 0x64;
        QElapsedTimer t;
        t.start();
        QVERIFY(!decode(span(nothing), &err, &unsupported));
        QVERIFY2(t.elapsed() < 5000, "garbage must be refused promptly");
        // A damaged long stream: the voice plays what decodes and ends; looping or not, it must terminate.
        const Bytes tone = readBytes(dataFile("tone.mp3"));
        Bytes longer;
        for (int i = 0; i < 40; i++) longer.insert(longer.end(), tone.begin(), tone.end());
        for (size_t i = 5000; i < longer.size(); i += 3000) longer[i] ^= 0xff;
        auto c = decode(span(longer), &err);
        if (c && c->streamed()) {
            auto s = c->open(true);
            std::vector<float> buf(2 * 1000);
            for (int i = 0; i < 4000; i++)
                if (s->read(48000, 1000, buf.data()) == 0) break;
        }
    }
    // The real vg MP3s (FUGUE_VG_DIR = a vgstation13 checkout; skipped otherwise).
    void vgMp3sDecode() {
        fugue::audio::setStreamThresholdForTests(0);
        NEEDS_MP3();
        const QByteArray vg = qgetenv("FUGUE_VG_DIR");
        if (vg.isEmpty()) QSKIP("set FUGUE_VG_DIR to a vgstation13 checkout");
        int n = 0;
        QDirIterator it(QString::fromUtf8(vg) + "/sound", QStringList() << "*.mp3", QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const Bytes b = readBytes(path);
            std::string err;
            auto c = decode(span(b), &err);
            QVERIFY2(c, qPrintable(path + ": " + QString::fromStdString(err)));
            QVERIFY2(peak(*c, 0, c->frames()) > 0.01f, qPrintable(path));
            qInfo("%s: %.2f s, %d Hz, %d ch, peak %.2f", qPrintable(QFileInfo(path).fileName()),
                  double(c->frames()) / c->rate, c->rate, c->channels, double(peak(*c, 0, c->frames())));
            n++;
        }
        QCOMPARE(n, 8);
    }
};

FUGUE_TEST_GUILESS_MAIN(AudioMp3Test)
#include "audio_mp3_test.moc"
