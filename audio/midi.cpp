#include "audio/midi.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include "audio/note.h"

#if FUGUE_HAVE_MIDI
// tsf.h decodes SF3 (Ogg-compressed) fonts when stb_vorbis's header was seen first; the implementation is compiled once,
// in stb_vorbis_impl.cpp, with the same defines.
#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "audio/third_party/stb_vorbis.c"
#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "audio/third_party/tsf.h"
#define TML_IMPLEMENTATION
#define TML_NO_STDIO
#include "audio/third_party/tml.h"
#endif

namespace fugue::audio {

#if FUGUE_HAVE_MIDI
namespace {
constexpr float kGainDb = -4.f;   // headroom: a chord of loud voices must not clip the mix
constexpr int kSynthVoices = 48;    // per synth instance
constexpr size_t kChunk = 512;    // frames per render call

std::mutex gProviderMu;           // guards the provider and the loaded-font state
MidiSoundfontProvider gProvider;
bool gAsked = false;
tsf* gFont = nullptr;             // master: never rendered on, only copied

// tsf_copy / tsf_close bump a shared, non-atomic reference count, and voices are closed on the mixer thread while the
// decoder thread copies, so every copy and close goes through one lock.
std::mutex gRefMu;

struct TsfDeleter {
    void operator()(tsf* f) const {
        std::lock_guard<std::mutex> g(gRefMu);
        tsf_close(f);
    }
};
using TsfPtr = std::unique_ptr<tsf, TsfDeleter>;

TsfPtr copyFont() {
    std::lock_guard<std::mutex> g(gProviderMu);
    if (!gFont) return nullptr;
    std::lock_guard<std::mutex> r(gRefMu);
    return TsfPtr(tsf_copy(gFont));
}

// Loads the font once, on the first MIDI clip. Returns false (reason in `why`) when there is none.
bool ensureFont(std::string* why) {
    std::lock_guard<std::mutex> g(gProviderMu);
    if (gFont) return true;
    if (gAsked) {
        if (why) *why = "no soundfont";
        return false;
    }
    gAsked = true;
    auto fail = [&](const std::string& s) {
        note("midi: no soundfont (" + s + ") - MIDI sounds stay silent");
        if (why) *why = "no soundfont (" + s + ")";
        return false;
    };
    if (!gProvider) return fail("none configured");
    std::string path, pwhy;
    path = gProvider(&pwhy);
    if (path.empty()) return fail(pwhy.empty() ? "provider returned nothing" : pwhy);
    const auto t0 = std::chrono::steady_clock::now();
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail("cannot open " + path);
    std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.empty() || data.size() > size_t(INT32_MAX)) return fail("unreadable " + path);
    tsf* f = tsf_load_memory(data.data(), int(data.size()));
    if (!f) return fail("not a usable soundfont: " + path);
    gFont = f;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const size_t slash = path.find_last_of("/\\");
    char line[256];
    std::snprintf(line, sizeof line, "midi: soundfont loaded (%s, %zu bytes, %d presets, %.0f ms)",
                  path.substr(slash == std::string::npos ? 0 : slash + 1).c_str(), data.size(), tsf_get_presetcount(f),
                  ms);
    note(line);
    return true;
}

// The parsed event list, shared (read-only) by every voice playing the same file.
struct Score {
    tml_message* head = nullptr;
    unsigned lengthMs = 0;  // time of the last event
    int notes = 0;
    ~Score() { tml_free(head); }
};

// One synth state walking one score. Time is kept in output frames; events are applied when their frame is reached.
class MidiPlayer {
public:
    MidiPlayer(std::shared_ptr<const Score> s, TsfPtr f) : score_(std::move(s)), f_(std::move(f)) {
        tsf_set_max_voices(f_.get(), kSynthVoices);
    }
    // Renders up to `frames` interleaved stereo frames at `rate`. Fewer than asked = the song ended (non-looping);
    // a looping song restarts from its first event.
    size_t read(int rate, size_t frames, float* out, bool loop) {
        if (rate != rate_) setRate(rate);
        size_t done = 0;
        while (done < frames) {
            if (cur_) {
                const uint64_t at = uint64_t(cur_->time) * uint64_t(rate_) / 1000;
                if (at <= pos_) {
                    apply(*cur_);
                    cur_ = cur_->next;
                    continue;
                }
                done += render(out + done * 2, size_t(std::min<uint64_t>(frames - done, at - pos_)));
                continue;
            }
            // Past the last event: let the release tails ring out, then the song is over.
            if (tailLeft_ < 0) tailLeft_ = int64_t(rate_) * kMidiTailMaxMs / 1000;
            if (tsf_active_voice_count(f_.get()) == 0 || tailLeft_ == 0) {
                if (!loop || sinceRestart_ == 0) break;  // a song with no length must not spin
                restart();
                continue;
            }
            const size_t n = render(out + done * 2, size_t(std::min<int64_t>({int64_t(frames - done), tailLeft_, int64_t(kChunk)})));
            tailLeft_ -= int64_t(n);
            done += n;
        }
        return done;
    }

private:
    void setRate(int rate) {
        if (rate_ > 0) pos_ = pos_ * uint64_t(rate) / uint64_t(rate_);
        rate_ = rate;
        tsf_set_output(f_.get(), TSF_STEREO_INTERLEAVED, rate, kGainDb);
        if (!started_) restart();
    }
    void restart() {
        tsf_reset(f_.get());
        tsf_set_output(f_.get(), TSF_STEREO_INTERLEAVED, rate_, kGainDb);
        tsf_channel_set_presetnumber(f_.get(), 9, 0, 1);  // channel 10 is the drum kit even with no program change
        cur_ = score_->head;
        pos_ = 0;
        sinceRestart_ = 0;
        tailLeft_ = -1;
        started_ = true;
    }
    size_t render(float* out, size_t n) {
        size_t left = n;
        while (left) {
            const size_t c = std::min(left, kChunk);
            tsf_render_float(f_.get(), out, int(c), 0);
            out += c * 2;
            left -= c;
        }
        pos_ += n;
        sinceRestart_ += n;
        return n;
    }
    void apply(const tml_message& m) {
        tsf* f = f_.get();
        switch (m.type) {
            case TML_PROGRAM_CHANGE: tsf_channel_set_presetnumber(f, m.channel, m.program, m.channel == 9); break;
            case TML_NOTE_ON:
                if (m.velocity > 0) tsf_channel_note_on(f, m.channel, m.key, float(m.velocity) / 127.f);
                else tsf_channel_note_off(f, m.channel, m.key);
                break;
            case TML_NOTE_OFF: tsf_channel_note_off(f, m.channel, m.key); break;
            case TML_PITCH_BEND: tsf_channel_set_pitchwheel(f, m.channel, m.pitch_bend); break;
            case TML_CONTROL_CHANGE: tsf_channel_midi_control(f, m.channel, m.control, m.control_value); break;
            default: break;
        }
    }

    std::shared_ptr<const Score> score_;
    TsfPtr f_;
    const tml_message* cur_ = nullptr;
    uint64_t pos_ = 0, sinceRestart_ = 0;
    int rate_ = 0;
    int64_t tailLeft_ = -1;
    bool started_ = false;
};

class MidiStream : public Stream {
public:
    MidiStream(std::shared_ptr<const Score> s, TsfPtr f, bool loop) : p_(std::move(s), std::move(f)), loop_(loop) {}
    size_t read(int rate, size_t frames, float* out) override { return p_.read(rate, frames, out, loop_); }

private:
    MidiPlayer p_;
    bool loop_;
};

void refuse(std::string* err, bool* unsupported, std::string why, bool unsup) {
    if (err) *err = std::move(why);
    if (unsupported) *unsupported = unsup;
}
}  // namespace

bool midiDecoder() { return true; }

void setMidiSoundfontProvider(MidiSoundfontProvider p) {
    std::lock_guard<std::mutex> g(gProviderMu);
    gProvider = std::move(p);
}

void resetMidiForTests() {
    std::lock_guard<std::mutex> g(gProviderMu);
    if (gFont) {
        std::lock_guard<std::mutex> r(gRefMu);
        tsf_close(gFont);
    }
    gFont = nullptr;
    gAsked = false;
    gProvider = nullptr;
}

std::shared_ptr<const Clip> decodeMidi(ByteSpan b, std::string* err, bool* unsupported) {
    if (unsupported) *unsupported = false;
    auto score = std::make_shared<Score>();
    score->head = tml_load_memory(b.data(), int(b.size()));
    if (!score->head) {
        refuse(err, unsupported, "midi: not a valid MIDI file", false);
        return nullptr;
    }
    int channels = 0, programs = 0;
    unsigned first = 0;
    tml_get_info(score->head, &channels, &programs, &score->notes, &first, &score->lengthMs);
    if (score->notes <= 0) {
        refuse(err, unsupported, "midi: no notes", false);
        return nullptr;
    }
    std::string why;
    if (!ensureFont(&why)) {
        refuse(err, unsupported, "midi (" + why + ")", true);
        return nullptr;
    }
    auto c = std::make_shared<Clip>();
    c->channels = 2;
    c->format = "midi";
    if (score->lengthMs > kMidiPreRenderMaxMs) {
        // Long music: a Stream per voice. A refused copy (out of memory) makes the voice end at once.
        c->sourceBytes = b.size();
        c->open = [score](bool loop) -> std::unique_ptr<Stream> {
            TsfPtr f = copyFont();
            if (!f) return nullptr;
            return std::make_unique<MidiStream>(score, std::move(f), loop);
        };
        return c;
    }
    TsfPtr f = copyFont();
    if (!f) {
        refuse(err, unsupported, "midi: out of memory", false);
        return nullptr;
    }
    MidiPlayer p(score, std::move(f));
    c->rate = kMidiRate;
    const size_t cap = size_t(kMidiPreRenderMaxMs + kMidiTailMaxMs) * kMidiRate / 1000;
    std::vector<float> buf(kChunk * 2);
    for (size_t total = 0; total < cap;) {
        const size_t n = p.read(kMidiRate, kChunk, buf.data(), false);
        c->samples.insert(c->samples.end(), buf.begin(), buf.begin() + long(n) * 2);
        total += n;
        if (n < kChunk) break;
    }
    // Trim the near-silent end (the tail render stops at the last voice, but a long release can end quietly).
    size_t keep = c->samples.size();
    while (keep >= 2 && std::abs(c->samples[keep - 1]) < 1e-5f && std::abs(c->samples[keep - 2]) < 1e-5f) keep -= 2;
    c->samples.resize(keep);
    if (c->samples.empty()) {
        refuse(err, unsupported, "midi: rendered silence (no instrument for its programs in the soundfont?)", false);
        return nullptr;
    }
    // The soundfont renders a single velocity-100 note quietly (a violin note peaks near 0.12), well below the Ogg
    // samples it plays beside. Bring a quiet pre-rendered clip up to a 0.5 peak (at most x4); loud ones stay as they are.
    float top = 0.f;
    for (float v : c->samples) top = std::max(top, std::abs(v));
    if (top > 1e-4f && top < 0.5f) {
        const float g = std::min(4.f, 0.5f / top);
        for (float& v : c->samples) v *= g;
    }
    return c;
}

#else  // !FUGUE_HAVE_MIDI

bool midiDecoder() { return false; }
void setMidiSoundfontProvider(MidiSoundfontProvider) {}
void resetMidiForTests() {}
std::shared_ptr<const Clip> decodeMidi(ByteSpan, std::string* err, bool* unsupported) {
    if (err) *err = "midi (built without FUGUE_MIDI)";
    if (unsupported) *unsupported = true;
    return nullptr;
}
#endif

}  // namespace fugue::audio
