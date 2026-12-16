// MP3 through dr_mp3 (audio/third_party/dr_mp3.h, public domain / MIT-0, built on minimp3). The decoder is picked by the file's
// bytes (decode.cpp sniff), never its name: vg ships two lobby songs that are MP3 data in files called .ogg.
//
// - Short files (up to kStreamAboveSeconds, 12 s) are decoded whole to float PCM and cached like Ogg and WAV: vg's MP3 sound
//   effects are 0.5-6 s.
// - Longer ones are streamed (audio/pcmstream.h): the clip keeps the file bytes and each voice decodes its own way through them,
//   a few KB of PCM at a time, so a 2.5 MB song costs 2.5 MB, not 100 MB of float, and creating the clip is a header scan, not a
//   second of decoding on the decoder thread.
// - Hostile input is bounded: kMp3MaxFileBytes (16 MB) before anything is parsed; a stream decodes per read; a corrupt file
//   ends its voice.
// Built when FUGUE_HAVE_MP3 is set (CMake option FUGUE_MP3, ON by default); without it MP3 is refused as unsupported.
#include <chrono>
#include "audio/clip.h"
#include "audio/note.h"
#include "audio/pcmstream.h"

#if FUGUE_HAVE_MP3
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "audio/third_party/dr_mp3.h"
#endif

namespace fugue::audio {

#if FUGUE_HAVE_MP3
namespace {
std::shared_ptr<const Clip> refuse(std::string* err, std::string why) {
    noteLimited("mp3-error", "mp3: " + why, 5000);
    if (err) *err = "mp3: " + std::move(why);
    return nullptr;
}

bool usableFormat(int rate, int channels) { return rate >= 8000 && rate <= 48000 && channels >= 1 && channels <= 2; }

// One dr_mp3 decoder over the shared file bytes, as a PcmSource: stereo float at the file's rate, restartable for a loop.
class Mp3Source : public PcmSource {
public:
    explicit Mp3Source(std::shared_ptr<const Bytes> data) : data_(std::move(data)), mp3_(new drmp3) {
        ok_ = drmp3_init_memory(mp3_.get(), data_->data(), data_->size(), nullptr) == DRMP3_TRUE;
        if (ok_) {
            rate = int(mp3_->sampleRate);
            channels_ = int(mp3_->channels);
            ok_ = usableFormat(rate, channels_);
        }
    }
    ~Mp3Source() override {
        if (ok_) drmp3_uninit(mp3_.get());
    }
    bool ok() const { return ok_; }
    size_t pull(float* out, size_t frames) override {
        if (!ok_) return 0;
        if (channels_ == 2) return size_t(drmp3_read_pcm_frames_f32(mp3_.get(), frames, out));
        // Mono: decode into the front of `out`, then spread backwards so the same buffer ends up stereo.
        const size_t n = size_t(drmp3_read_pcm_frames_f32(mp3_.get(), frames, out));
        for (size_t i = n; i-- > 0;) out[i * 2] = out[i * 2 + 1] = out[i];
        return n;
    }
    bool restart() override { return ok_ && drmp3_seek_to_pcm_frame(mp3_.get(), 0) == DRMP3_TRUE; }

private:
    std::shared_ptr<const Bytes> data_;
    std::unique_ptr<drmp3> mp3_;  // large, and it keeps pointers into data_
    int channels_ = 0;
    bool ok_ = false;
};
}  // namespace

bool mp3Decoder() { return true; }

std::shared_ptr<const Clip> decodeMp3(ByteSpan b, std::string* err, bool* unsupported) {
    if (unsupported) *unsupported = false;
    if (b.size() > kMp3MaxFileBytes) return refuse(err, "file too large (" + std::to_string(b.size()) + " bytes)");
    const auto t0 = std::chrono::steady_clock::now();
    auto data = std::make_shared<const Bytes>(b.begin(), b.end());
    // Length first: a scan of the frame headers, no decoding. It also validates the stream.
    int rate = 0, channels = 0;
    drmp3_uint64 totalFrames = 0;
    {
        drmp3 mp3;
        if (!drmp3_init_memory(&mp3, data->data(), data->size(), nullptr)) return refuse(err, "not a decodable MP3 stream");
        rate = int(mp3.sampleRate);
        channels = int(mp3.channels);
        if (usableFormat(rate, channels)) totalFrames = drmp3_get_pcm_frame_count(&mp3);
        drmp3_uninit(&mp3);
    }
    if (!usableFormat(rate, channels))
        return refuse(err, "unusable format (" + std::to_string(rate) + " Hz, " + std::to_string(channels) + " ch)");
    if (totalFrames == 0) return refuse(err, "no audio frames decoded (corrupt or truncated)");
    const double seconds = double(totalFrames) / double(rate);

    if (seconds > kStreamAboveSeconds) {
        auto s = std::make_shared<Clip>();
        s->rate = 0;  // "the mixer's own": the stream resamples to whatever rate it is asked for
        s->channels = 2;
        s->format = "mp3";
        s->sourceBytes = b.size();
        s->open = [data](bool loop) -> std::unique_ptr<Stream> {
            auto src = std::make_unique<Mp3Source>(data);
            if (!src->ok()) return nullptr;
            return std::make_unique<ResampledStream>(std::move(src), loop);
        };
        char line[200];
        std::snprintf(line, sizeof line, "mp3: streaming %zu bytes (%.0f s, %d Hz, %d ch)", b.size(), seconds, rate, channels);
        noteLimited("mp3-open", line, 2000);
        return s;
    }

    auto c = std::make_shared<Clip>();
    c->rate = rate;
    c->channels = channels;
    c->format = "mp3";
    {
        drmp3 mp3;
        if (!drmp3_init_memory(&mp3, data->data(), data->size(), nullptr)) return refuse(err, "not a decodable MP3 stream");
        std::vector<float> buf(size_t(4096) * size_t(channels));
        const size_t maxFrames = size_t(double(rate) * kStreamAboveSeconds) + 4096;  // the scan said <= 12 s; a lying stream stops here
        while (c->frames() < maxFrames) {
            const drmp3_uint64 n = drmp3_read_pcm_frames_f32(&mp3, 4096, buf.data());
            if (n == 0) break;
            c->samples.insert(c->samples.end(), buf.begin(), buf.begin() + long(n) * channels);
        }
        drmp3_uninit(&mp3);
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
