// Android PCM output through AAudio (NDK, API 26+; the app's minSdk is 28).
//
// A shared-mode, s16 stereo output stream at the Player's rate, driven with BLOCKING AAudioStream_write - the same
// contract the Windows and Core Audio sinks give Player::outputLoop: write() returns once the device has taken the
// block, which is the pacing, and false means the stream is broken so the Player re-opens through its backoff path
// (headphones unplugged / Bluetooth switch surface as AAUDIO_ERROR_DISCONNECTED from the next write).
//
// Lifecycle: write() consults PlayGate. While the app is not Active (or audio focus is lost transiently) the stream is
// paused and the block is dropped after a block-length sleep, so the mixer keeps its wall-clock timeline (a sound that
// ends while backgrounded ends) and shutdown stays prompt. On return the stream restarts. Audio focus is requested when
// output starts/resumes and abandoned when it pauses for the app going to the background or when the sink closes; the
// request itself lives in Java (FugueAudioFocus) behind PlayGate's focus hook, because this module is Qt-free.
#include "audio/sink.h"
#ifdef __ANDROID__
#include <aaudio/AAudio.h>
#include <algorithm>
#include <chrono>
#include <thread>
#include <vector>
#include "audio/clip.h"
#include "audio/gate.h"
#include "audio/note.h"

namespace fugue::audio {
namespace {
constexpr int64_t kWriteTimeoutNs = 200 * 1000 * 1000;  // one blocking attempt
constexpr int kStallMs = 1500;                          // no progress for this long = the device is wedged
constexpr int kTargetFrames = 2048;                     // ~46 ms at 44.1 kHz: two Player blocks

const char* perfName(aaudio_performance_mode_t m) {
    switch (m) {
        case AAUDIO_PERFORMANCE_MODE_LOW_LATENCY: return "low-latency";
        case AAUDIO_PERFORMANCE_MODE_POWER_SAVING: return "power-saving";
        default: return "none";
    }
}
const char* sharingName(aaudio_sharing_mode_t m) { return m == AAUDIO_SHARING_MODE_EXCLUSIVE ? "exclusive" : "shared"; }

class AAudioSink final : public Sink {
public:
    explicit AAudioSink(int rate) : rate_(rate) {}
    ~AAudioSink() override { close(); }

    bool open(std::string* err) {
        AAudioStreamBuilder* b = nullptr;
        aaudio_result_t r = AAudio_createStreamBuilder(&b);
        if (r != AAUDIO_OK) return fail(err, "createStreamBuilder", r);
        AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(b, 2);
        AAudioStreamBuilder_setSampleRate(b, rate_);
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
        AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_MUSIC);
        r = AAudioStreamBuilder_openStream(b, &s_);
        AAudioStreamBuilder_delete(b);
        if (r != AAUDIO_OK) {
            s_ = nullptr;
            return fail(err, "openStream", r);
        }
        const int gotRate = AAudioStream_getSampleRate(s_);
        if (gotRate != rate_) {  // the mixer renders at rate_; a different device rate would pitch-shift everything
            const std::string why = "device rate " + std::to_string(gotRate) + " != requested " + std::to_string(rate_);
            AAudioStream_close(s_);
            s_ = nullptr;
            if (err) *err = "AAudio: " + why;
            return false;
        }
        burst_ = std::max(1, AAudioStream_getFramesPerBurst(s_));
        capacity_ = std::max(burst_, AAudioStream_getBufferCapacityInFrames(s_));
        int target = ((kTargetFrames + burst_ - 1) / burst_) * burst_;  // whole bursts
        target = std::min(target, capacity_);
        bufSize_ = AAudioStream_setBufferSizeInFrames(s_, target);
        if (bufSize_ <= 0) bufSize_ = target;
        // Prime with silence (a stream accepts writes before it starts) so the first device callback finds data.
        std::vector<int16_t> silence(size_t(bufSize_) * 2, 0);
        (void)AAudioStream_write(s_, silence.data(), bufSize_, 0);
        xruns_ = 0;
        note("android sink: opened rate=" + std::to_string(gotRate) + " frames/burst=" + std::to_string(burst_) +
             " buf=" + std::to_string(bufSize_) + "/" + std::to_string(capacity_) +
             " perf=" + perfName(AAudioStream_getPerformanceMode(s_)) +
             " sharing=" + sharingName(AAudioStream_getSharingMode(s_)) +
             " device=" + std::to_string(AAudioStream_getDeviceId(s_)));
        return true;
    }

    bool write(const float* p, size_t frames, std::string* err) override {
        if (!s_) {
            if (err) *err = "closed";
            return false;
        }
        PlayGate& gate = PlayGate::instance();
        const OutputStep step = nextStep(running_, gate.shouldPlay());
        if (step == OutputStep::Pause) pauseOutput(gate);
        if (!gate.shouldPlay()) {
            // Gated: drop the block, taking a block's worth of time so the output loop stays paced.
            std::this_thread::sleep_for(std::chrono::microseconds(int64_t(frames) * 1000000 / rate_));
            return true;
        }
        if (step == OutputStep::Resume || !running_) {
            if (!resumeOutput(gate, err)) return false;
        }
        pcm_.resize(frames * 2);
        for (size_t i = 0; i < frames * 2; i++) pcm_[i] = toS16(p[i]);
        const int16_t* q = pcm_.data();
        size_t left = frames;
        auto progress = std::chrono::steady_clock::now();
        while (left) {
            const aaudio_result_t n = AAudioStream_write(s_, q, int32_t(left), kWriteTimeoutNs);
            if (n < 0) {
                if (n == AAUDIO_ERROR_DISCONNECTED)
                    note("android sink: output device disconnected (route changed) - reopening");
                if (err) *err = std::string("AAudio write: ") + AAudio_convertResultToText(n);
                return false;
            }
            if (n > 0) {
                q += size_t(n) * 2;
                left -= size_t(n);
                progress = std::chrono::steady_clock::now();
                continue;
            }
            if (std::chrono::steady_clock::now() - progress > std::chrono::milliseconds(kStallMs)) {
                if (err) *err = "audio device stalled";
                return false;
            }
            if (!PlayGate::instance().shouldPlay()) return true;  // gated while blocked: drop the rest
        }
        growOnUnderrun();
        return true;
    }

    void close() override {
        if (s_) {
            AAudioStream_close(s_);  // stops the stream first
            s_ = nullptr;
            running_ = false;
            note("android sink: closed");
        }
        releaseFocus(PlayGate::instance());
    }
    std::string name() const override { return "aaudio"; }

private:
    bool fail(std::string* err, const char* what, aaudio_result_t r) {
        if (err) *err = std::string("AAudio ") + what + ": " + AAudio_convertResultToText(r);
        return false;
    }
    void acquireFocus(PlayGate& g) {
        if (holdsFocus_) return;
        holdsFocus_ = true;
        if (auto h = g.focusHook()) {
            const bool granted = h(true);
            if (granted)
                g.setFocusLost(false);  // a fresh grant: any earlier transient loss is over
            else
                note("android sink: audio focus request refused - playing anyway");
        }
    }
    void releaseFocus(PlayGate& g) {
        if (!holdsFocus_) return;
        holdsFocus_ = false;
        if (auto h = g.focusHook()) h(false);
    }
    bool resumeOutput(PlayGate& g, std::string* err) {
        acquireFocus(g);
        aaudio_result_t r = AAudioStream_requestStart(s_);
        if (r != AAUDIO_OK) return fail(err, "requestStart", r);
        if (wasPaused_) note("android sink: resumed");
        wasPaused_ = false;
        running_ = true;
        return true;
    }
    void pauseOutput(PlayGate& g) {
        const char* why = g.reason();
        (void)AAudioStream_requestPause(s_);
        running_ = false;
        wasPaused_ = true;
        // Hold focus across a transient loss (the system then reports the gain); give it up when backgrounded.
        if (!g.appActive()) releaseFocus(g);
        note(std::string("android sink: paused (") + why + ")");
    }
    void growOnUnderrun() {
        const int x = AAudioStream_getXRunCount(s_);
        if (x <= xruns_) return;
        xruns_ = x;
        if (bufSize_ >= capacity_) return;
        const int want = std::min(capacity_, bufSize_ + burst_);
        const int got = AAudioStream_setBufferSizeInFrames(s_, want);
        if (got > 0) bufSize_ = got;
        note("android sink: underrun #" + std::to_string(x) + ", buffer now " + std::to_string(bufSize_) + " frames");
    }

    int rate_;
    AAudioStream* s_ = nullptr;
    int burst_ = 1, capacity_ = 1, bufSize_ = 1, xruns_ = 0;
    bool running_ = false, wasPaused_ = false, holdsFocus_ = false;
    std::vector<int16_t> pcm_;
};
}  // namespace

std::unique_ptr<Sink> openAndroidSink(int rate, std::string* err) {
    auto sink = std::make_unique<AAudioSink>(rate);
    if (!sink->open(err)) return nullptr;
    return sink;
}
}  // namespace fugue::audio
#endif
