#include <QtTest>
#include "tests/testmain.h"
#include "audio/clip.h"
#include "audio/mixer.h"

using namespace fugue::audio;

// The mixer's loop handling that synthesised clips rely on (audio/mixer.cpp renderVoice/start): where a loop wraps, what
// the interpolation sees at the wrap, and where a reversed loop starts.
namespace {
// A mono clip at half the mixer's rate, so a voice steps 0.5 frames per output frame and interpolates between frames.
std::shared_ptr<Clip> clip(std::vector<float> samples, size_t loopFrames) {
    auto c = std::make_shared<Clip>();
    c->rate = 22050;
    c->channels = 1;
    c->samples = std::move(samples);
    c->loopFrames = loopFrames;
    c->format = "test";
    return c;
}
std::vector<float> play(std::shared_ptr<Clip> c, double frequency, size_t frames) {
    Mixer m(44100);
    Cmd cmd;
    cmd.channel = 1;
    cmd.clip = std::move(c);
    cmd.volume = 1;
    cmd.repeat = kRepeatLoop;
    cmd.frequency = frequency;
    m.apply(cmd);
    std::vector<float> out(frames * 2);
    m.render(out.data(), frames);
    std::vector<float> left(frames);
    for (size_t i = 0; i < frames; i++) left[i] = out[i * 2];
    return left;
}
}  // namespace

class AudioLoopTest : public QObject {
    Q_OBJECT
private slots:
    void aCutLoopInterpolatesIntoFrameZeroNotTheTail() {
        // Frames 0..3 are the loop; 4..7 are a release tail that a loop must never reach.
        const auto out = play(clip({0.1f, 0.2f, 0.3f, 0.4f, 0.9f, 0.9f, 0.9f, 0.9f}, 4), 0, 10);
        const float want[] = {0.1f, 0.15f, 0.2f, 0.25f, 0.3f, 0.35f, 0.4f, 0.25f /* (0.4 + frame 0) / 2 */, 0.1f, 0.15f};
        for (int i = 0; i < 10; i++) QVERIFY2(std::abs(out[size_t(i)] - want[i]) < 1e-5f, qPrintable(QString::number(i)));
    }
    void aWholeClipLoopAlsoWrapsIntoFrameZero() {
        const auto out = play(clip({0.1f, 0.2f, 0.3f, 0.4f}, 0), 0, 10);
        QVERIFY(std::abs(out[6] - 0.4f) < 1e-5f);
        QVERIFY2(std::abs(out[7] - 0.25f) < 1e-5f, "between the last frame and the first, not a hold on the last");
        QVERIFY(std::abs(out[8] - 0.1f) < 1e-5f);
    }
    void aReversedCutLoopStartsAtTheLoopEnd() {
        // frequency -1: the native rate backwards. It starts at the last frame OF THE LOOP (0.4), not at the end of the clip (0.9).
        const auto out = play(clip({0.1f, 0.2f, 0.3f, 0.4f, 0.9f, 0.9f, 0.9f, 0.9f}, 4), -1, 4);
        QVERIFY2(std::abs(out[0] - 0.4f) < 1e-5f, qPrintable(QString::number(double(out[0]))));
        QVERIFY(out[1] < 0.4f && out[1] > 0.3f);
        // With no cut loop it still starts at the very end of the clip.
        const auto whole = play(clip({0.1f, 0.2f, 0.3f, 0.4f}, 0), -1, 2);
        QVERIFY(std::abs(whole[0] - 0.4f) < 1e-5f);
    }
};

FUGUE_TEST_GUILESS_MAIN(AudioLoopTest)
#include "audio_loop_test.moc"