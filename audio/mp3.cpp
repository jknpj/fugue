// MP3 through dr_mp3 (audio/third_party/dr_mp3.h, public domain / MIT-0, built on minimp3), decoded whole to float PCM
// like the Ogg and WAV paths: vg's MP3s are short sound effects (the longest is 141 KB, about 9 s), so there is no reason to
// stream. Memory is bounded: input over kMp3MaxFileBytes (1 MB) and anything that would decode to more than kMp3MaxSeconds (30 s) of audio
// are refused (30 s of stereo float is about 10 MB of the 64 MB clip cache). Built when FUGUE_HAVE_MP3 is set (CMake option
// FUGUE_MP3, ON by default); without it MP3 is refused as unsupported, as it always was.
#include <chrono>
#include "audio/clip.h"
#include "audio/note.h"

#if FUGUE_HAVE_MP3
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "audio/third_party/dr_mp3.h"
#endif

namespace fugue::audio {

#if FUGUE_HAVE_MP3
namespace {
constexpr size_t kMp3MaxFileBytes = size_t(1) << 20;  // vg's largest MP3 is 141 KB
constexpr size_t kMp3MaxSeconds = 30;                // and the longest is 5.8 s: 30 s of stereo float is 10 MB

std::shared_ptr<const Clip> refuse(std::string* err, std::string why) {
    noteLimited("mp3-error", "mp3: " + why, 5000);
    if (err) *err = "mp3: " + std::move(why);
    return nullptr;
}
}  // namespace

bool mp3Decoder() { return true; }

std::shared_ptr<const Clip> decodeMp3(ByteSpan b, std::string* err, bool* unsupported) {
    if (unsupported) *unsupported = false;
    if (b.size() > kMp3MaxFileBytes) return refuse(err, "file too large (" + std::to_string(b.size()) + " bytes)");
    const auto t0 = std::chrono::steady_clock::now();
    drmp3 mp3;
    if (!drmp3_init_memory(&mp3, b.data(), b.size(), nullptr)) return refuse(err, "not a decodable MP3 stream");
    struct Closer {
        drmp3* m;
        ~Closer() { drmp3_uninit(m); }
    } closer{&mp3};
    const int rate = int(mp3.sampleRate), channels = int(mp3.channels);
    if (rate < 8000 || rate > 48000 || channels < 1 || channels > 2)
        return refuse(err, "unusable format (" + std::to_string(rate) + " Hz, " + std::to_string(channels) + " ch)");
    auto c = std::make_shared<Clip>();
    c->rate = rate;
    c->channels = channels;
    c->format = "mp3";
    const size_t maxFrames = size_t(rate) * kMp3MaxSeconds;
    std::vector<float> buf(size_t(4096) * size_t(channels));
    for (;;) {
        const drmp3_uint64 n = drmp3_read_pcm_frames_f32(&mp3, 4096, buf.data());
        if (n == 0) break;
        c->samples.insert(c->samples.end(), buf.begin(), buf.begin() + long(n) * channels);
        if (c->frames() > maxFrames)
            return refuse(err, "longer than " + std::to_string(kMp3MaxSeconds) + " s (long MP3s are not streamed)");
    }
    if (c->samples.empty()) return refuse(err, "no audio frames decoded (corrupt or truncated)");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    char line[200];
    std::snprintf(line, sizeof line, "mp3: decoded %zu bytes -> %.2f s, %d Hz, %d ch (%.0f ms)", b.size(),
                  double(c->frames()) / rate, rate, channels, ms);
    noteLimited("mp3-open", line, 2000);
    return c;
}

#else  // !FUGUE_HAVE_MP3

bool mp3Decoder() { return false; }
std::shared_ptr<const Clip> decodeMp3(ByteSpan, std::string* err, bool* unsupported) {
    if (err) *err = "mp3 (built without FUGUE_MP3)";
    if (unsupported) *unsupported = true;
    return nullptr;
}
#endif

}  // namespace fugue::audio
