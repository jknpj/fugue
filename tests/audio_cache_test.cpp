#include <QFile>
#include <QtTest>
#include <atomic>
#include <chrono>
#include <thread>
#include "tests/testmain.h"
#include "audio/clip.h"
#include "audio/midi.h"
#include "audio/player.h"

using namespace fugue::audio;
using fugue::Bytes;

namespace {
// A mono 16-bit WAV of `seconds` of silence at 44.1 kHz: decodes to 4 * 44100 * seconds bytes of float samples.
Bytes wav(double seconds) {
    return encodeWav16(44100, 1, std::vector<float>(size_t(44100 * seconds), 0.f));
}
SoundMsg quiet() {
    SoundMsg s;
    s.volume = 0;
    return s;
}
QString dataFile(const char* name) {
    return QString::fromUtf8(FUGUE_TEST_DATA_DIR) + "/midi/" + name;
}
Bytes readBytes(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray b = f.readAll();
    return Bytes(b.begin(), b.end());
}
}  // namespace

class AudioCacheTest : public QObject {
    Q_OBJECT
private slots:
    void cleanup() { resetMidiForTests(); }

    // The clip cache is LRU: a clip that is played again survives, the one nobody touched goes first (FIFO would have
    // evicted the oldest clip, A, however recently it was heard). Budget unchanged: 64 MB of decoded samples.
    void evictsTheLeastRecentlyUsedClip() {
        Player p("none");
        // Four clips of ~17.6 MB each (100 s of mono float): three fit in the 64 MB budget, a fourth does not.
        const Bytes a = wav(100), b = wav(100), c = wav(100), d = wav(100);
        p.play(quiet(), 1, a, "A");
        p.play(quiet(), 2, b, "B");
        p.play(quiet(), 3, c, "C");
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(1) && p.hasClip(2) && p.hasClip(3), 15000);
        p.play(quiet(), 1, {}, "A");  // a hit on the cached clip: A is now the newest
        // The decoder is a single queue, so by the time D has decoded A's touch (queued before it) has run.
        p.play(quiet(), 4, d, "D");
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(4), 15000);
        QVERIFY2(p.hasClip(1), "the clip that was just played again must stay");
        QVERIFY2(!p.hasClip(2), "the least recently used clip must go");
        QVERIFY(p.hasClip(3));
        QVERIFY(p.hasClip(4));
    }

    // MIDI work (font load, pre-render) lives on its own worker: an Ogg/WAV that arrives meanwhile is decoded at once.
    void midiNeverMakesOtherSoundsWait() {
#if !FUGUE_HAVE_MIDI
        QSKIP("built without FUGUE_MIDI");
#else
        std::atomic<bool> loading{false};
        setMidiSoundfontProvider([&](std::string*) {
            loading = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));  // a slow soundfont load
            return (dataFile("test.sf2")).toStdString();
        });
        Player p("none");
        const Bytes note = readBytes(dataFile("note.mid"));
        QVERIFY(!note.empty());
        p.play(quiet(), 10, note, "note");
        QTRY_VERIFY_WITH_TIMEOUT(loading.load(), 3000);  // the load started as soon as the MIDI bytes arrived
        QElapsedTimer t;
        t.start();
        p.play(quiet(), 11, wav(0.2), "sfx");
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(11), 3000);
        QVERIFY2(t.elapsed() < 600, qPrintable(QString("a WAV waited %1 ms behind the MIDI font load").arg(t.elapsed())));
        QVERIFY(!p.hasClip(10));  // the note is still waiting for its font
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(10), 6000);
        auto st = p.stats();
        QCOMPARE(st.byFormat["midi"], 1);
        QCOMPARE(st.byFormat["wav"], 1);
#endif
    }
    // A note refused only because the font is not there yet is not cached as refused: the next play can succeed.
    void aMidiRefusedForWantOfAFontIsNotCachedAsRefused() {
#if !FUGUE_HAVE_MIDI
        QSKIP("built without FUGUE_MIDI");
#else
        setMidiRetryBackoffForTests(400);  // the second ask is refused for 400 ms, as after a real failure
        std::atomic<int> asked{0};
        setMidiSoundfontProvider([&](std::string* why) {
            if (asked++ == 0) {
                *why = "disk full";
                return std::string();
            }
            return dataFile("test.sf2").toStdString();
        });
        Player p("none");
        const Bytes note = readBytes(dataFile("note.mid"));
        p.play(quiet(), 20, note, "note");
        QTRY_VERIFY_WITH_TIMEOUT(asked.load() >= 1, 3000);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        QVERIFY2(!p.hasClip(20), "a transient refusal must not become a cached one");
        std::this_thread::sleep_for(std::chrono::milliseconds(500));  // past the backoff
        p.play(quiet(), 20, note, "note");  // the next play asks for the font again
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(20), 5000);
        QCOMPARE(p.stats().byFormat["midi"], 1);
        QCOMPARE(p.stats().undecodable, 0);
#endif
    }
    // A one-shot note that waited over 1.5 s in the MIDI queue is cached but not played (and not counted as played); a clip
    // with `repeat` (music) always plays, however late. Both wait here behind a slow soundfont load.
    void staleOneShotsAreDroppedButRepeatingClipsAlwaysPlay() {
#if !FUGUE_HAVE_MIDI
        QSKIP("built without FUGUE_MIDI");
#else
        setMidiSoundfontProvider([](std::string*) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1800));  // longer than the 1.5 s staleness limit
            return dataFile("test.sf2").toStdString();
        });
        Player p("none");
        const Bytes note = readBytes(dataFile("note.mid"));
        SoundMsg looping = quiet();
        looping.repeat = 1;
        SoundMsg oneShot = quiet();
        p.play(looping, 30, note, "looping");
        p.play(oneShot, 31, note, "oneshot");
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(30) && p.hasClip(31), 8000);
        QCOMPARE(p.stats().played, 1);                  // the dropped note is not counted
        QCOMPARE(int(p.mixer().active()), 1);           // only the repeating clip is sounding
        QVERIFY2(p.hasClip(31), "a dropped note is still cached for next time");
        // Once the font is loaded a fresh one-shot is not stale and plays.
        p.play(oneShot, 32, note, "fresh");
        QTRY_VERIFY_WITH_TIMEOUT(p.stats().played == 2, 3000);
        QCOMPARE(int(p.mixer().active()), 2);
#endif
    }
    // A non-MIDI clip is never subject to the staleness rule, however long it sat in the queue.
    void oggAndWavAreNeverDroppedAsStale() {
        Player p("none");
        p.play(quiet(), 40, wav(0.3), "wav");
        QTRY_VERIFY_WITH_TIMEOUT(p.hasClip(40), 3000);
        QCOMPARE(p.stats().played, 1);
    }};

FUGUE_TEST_GUILESS_MAIN(AudioCacheTest)
#include "audio_cache_test.moc"
