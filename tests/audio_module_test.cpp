#include <QDirIterator>
#include <QFile>
#include <QtTest>
#include <cmath>
#include <cstring>
#include "tests/testmain.h"
#include "audio/clip.h"

using namespace fugue::audio;
using fugue::ByteSpan;
using fugue::Bytes;

namespace {
QString dataFile(const char* name) { return QString::fromUtf8(FUGUE_TEST_DATA_DIR) + "/module/" + name; }
Bytes readBytes(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return Bytes(b.begin(), b.end());
}
ByteSpan span(const Bytes& b) { return ByteSpan(b.data(), b.size()); }
float peak(const std::vector<float>& v, size_t fromFrame, size_t toFrame) {
    float p = 0;
    for (size_t i = fromFrame; i < toFrame && i * 2 < v.size(); i++) p = std::max(p, std::abs(v[i * 2]));
    return p;
}
// Reads a Stream until it ends or `maxFrames`.
std::vector<float> readAll(Stream& s, int rate, size_t maxFrames) {
    std::vector<float> all, buf(2 * 1000);
    while (all.size() / 2 < maxFrames) {
        const size_t want = std::min<size_t>(1000, maxFrames - all.size() / 2);
        const size_t n = s.read(rate, want, buf.data());
        all.insert(all.end(), buf.begin(), buf.begin() + long(n) * 2);
        if (n < want) break;
    }
    return all;
}
}  // namespace

class AudioModuleTest : public QObject {
    Q_OBJECT
private slots:
    void refusedWithoutLibopenmpt() {
        if (moduleDecoder()) QSKIP("libopenmpt is built in");
        const Bytes b = readBytes(dataFile("tone.mod"));
        QVERIFY(!b.empty());
        std::string err;
        bool unsupported = false;
        QVERIFY(!decode(span(b), &err, &unsupported));
        QVERIFY(unsupported);
        QVERIFY2(err.find("libopenmpt") != std::string::npos, err.c_str());
    }
    void moduleIsRecognised() {
        const Bytes b = readBytes(dataFile("tone.mod"));
        QVERIFY(!b.empty());
        QCOMPARE(sniff(span(b)), std::string("mod"));
    }
    void aModuleIsAStreamThatEnds() {
        if (!moduleDecoder()) QSKIP("built without libopenmpt");
        const Bytes b = readBytes(dataFile("tone.mod"));
        std::string err;
        bool unsupported = true;
        auto c = decode(span(b), &err, &unsupported);
        QVERIFY2(c, err.c_str());
        QVERIFY(!unsupported);
        QVERIFY(c->streamed());
        QCOMPARE(c->format, std::string("mod"));
        auto s = c->open(false);
        QVERIFY(s);
        const int rate = 48000;
        const std::vector<float> all = readAll(*s, rate, size_t(rate) * 20);
        const double secs = double(all.size() / 2) / rate;
        QVERIFY2(secs > 1.5 && secs < 3.0, qPrintable(QString::number(secs)));  // 16 rows of 0.12 s
        QVERIFY2(peak(all, 2000, 20000) > 0.05f, "the module must sound");
    }
    void aLoopingModuleNeverEnds() {
        if (!moduleDecoder()) QSKIP("built without libopenmpt");
        const Bytes b = readBytes(dataFile("tone.mod"));
        auto c = decode(span(b));
        QVERIFY(c && c->streamed());
        auto s = c->open(true);
        QVERIFY(s);
        const int rate = 48000;
        std::vector<float> buf(2 * 1000);
        size_t got = 0;
        while (got < size_t(rate) * 8) {  // four passes of the 1.9 s song
            const size_t n = s->read(rate, 1000, buf.data());
            QVERIFY2(n == 1000, "a looping module never returns short");
            got += n;
        }
    }
    void corruptAndOversizeModulesAreFailures() {
        if (!moduleDecoder()) QSKIP("built without libopenmpt");
        Bytes b = readBytes(dataFile("tone.mod"));
        std::string err;
        bool unsupported = true;
        // A module is recognised by its tag; garbage behind it must be refused by libopenmpt, not crash.
        Bytes junk(5000);
        for (size_t i = 0; i < junk.size(); i++) junk[i] = uint8_t(i * 2654435761u >> 11);
        std::memcpy(junk.data() + 0x438, "M.K.", 4);
        (void)decode(span(junk), &err, &unsupported);
        // Every prefix, at a stride: whatever libopenmpt makes of it, no crash.
        for (size_t n = 0; n < b.size(); n += 131) {
            Bytes cut(b.begin(), b.begin() + long(n));
            (void)decode(span(cut), &err);
        }
        Bytes huge((size_t(8) << 20) + 1, 0);
        std::memcpy(huge.data() + 0x438, "M.K.", 4);
        unsupported = true;
        QVERIFY(!decode(span(huge), &err, &unsupported));
        QVERIFY2(err.find("too large") != std::string::npos, err.c_str());
        QVERIFY(!unsupported);
    }

    // The real vg tracker files (FUGUE_VG_DIR = a vgstation13 checkout; skipped otherwise): the three lobby modules.
    void vgModulesPlay() {
        if (!moduleDecoder()) QSKIP("built without libopenmpt");
        const QByteArray vg = qgetenv("FUGUE_VG_DIR");
        if (vg.isEmpty()) QSKIP("set FUGUE_VG_DIR to a vgstation13 checkout");
        int n = 0;
        for (const char* ext : {"*.mod", "*.s3m", "*.xm"}) {
            QDirIterator it(QString::fromUtf8(vg) + "/sound", QStringList() << ext, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString path = it.next();
                const Bytes b = readBytes(path);
                std::string err;
                auto c = decode(span(b), &err);
                QVERIFY2(c, qPrintable(path + ": " + QString::fromStdString(err)));
                auto s = c->open(false);
                QVERIFY2(s, qPrintable(path));
                const std::vector<float> pcm = readAll(*s, 48000, size_t(48000) * 10);
                QVERIFY2(pcm.size() / 2 >= size_t(48000) * 10, qPrintable(path + " ended inside its first 10 s"));
                QVERIFY2(peak(pcm, 0, pcm.size() / 2) > 0.02f, qPrintable(path));
                qInfo("%s: %s, 10 s rendered, peak %.2f", qPrintable(QFileInfo(path).fileName()), c->format.c_str(),
                      double(peak(pcm, 0, pcm.size() / 2)));
                n++;
            }
        }
        QCOMPARE(n, 3);
    }
};

FUGUE_TEST_GUILESS_MAIN(AudioModuleTest)
#include "audio_module_test.moc"
