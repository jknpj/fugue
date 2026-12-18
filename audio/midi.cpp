#include "audio/midi.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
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
// One fixed gain for every MIDI clip, pre-rendered and streamed alike, so a note is as loud next to a song as it is alone.
// Calibrated against vg's own Ogg sounds (tests/audio_midi_test.cpp calibrateGainAgainstVgOgg, FUGUE_VG_DIR set; RMS of
// the first 0.5 s, dBFS): at 0 dB the 563 MIDI instrument notes have a median of -20.3, vg's sound effects -20.1
// (273 files), items -27.3, Ogg piano/guitar notes -33.8/-37.6. The loudest families already peak at -3.9 dBFS (recorder)
// at 0 dB, and the polyphonic lobby tune at -0.7 dBFS, so there is no headroom to go higher; the quiet Ogg instruments
// (which vg plays at the same volume) are not a target worth matching.
constexpr float kGainDb = 0.f;
constexpr int kSynthVoices = 48;  // per synth instance
constexpr size_t kChunk = 512;    // frames per render call
constexpr int kFontRetryMaxMs = 30000;

// Never destroyed: voices close on the mixer thread, which can outlive static destruction at exit.
std::mutex& gProviderMu = *new std::mutex;  // guards the provider and the font state below
MidiSoundfontProvider gProvider;
tsf* gFont = nullptr;  // master: never rendered on, only copied
int gFails = 0;        // failed load attempts so far
bool gGaveUp = false;  // no provider, or kFontRetryMaxTries failures: final for the session
int64_t gNextTryMs = 0;
int gBackoffBaseMs = 1000;
std::atomic<bool> gMayRetry{false};

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// tsf_copy / tsf_close bump a shared, non-atomic reference count, and voices are closed on the mixer thread while the
// MIDI worker copies, so every copy and close goes through one lock.
std::mutex& gRefMu = *new std::mutex;  // never destroyed, see gProviderMu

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

// Loads the font on demand. Returns false (reason in `why`) while there is none; failures back off 1,2,4.. s (capped at
// 30 s) and stop after kFontRetryMaxTries, so a transient fault (a full disk, a half-copied asset) is not permanent.
bool ensureFont(std::string* why) {
    std::lock_guard<std::mutex> g(gProviderMu);
    if (gFont) return true;
    if (gGaveUp) {
        if (why) *why = "no soundfont";
        return false;
    }
    if (nowMs() < gNextTryMs) {
        if (why) *why = "no soundfont (retrying shortly)";
        return false;
    }
    auto fail = [&](const std::string& s) {
        gFails++;
        if (!gProvider || gFails >= kFontRetryMaxTries) {
            gGaveUp = true;
            gMayRetry = false;
            note("midi: no soundfont (" + s + ") - MIDI sounds stay silent" +
                 (gProvider ? " (gave up after " + std::to_string(gFails) + " tries)" : ""));
        } else {
            const int64_t delay = std::min<int64_t>(int64_t(gBackoffBaseMs) << (gFails - 1), kFontRetryMaxMs);
            gNextTryMs = nowMs() + delay;
            gMayRetry = true;
            note("midi: no soundfont (" + s + ") - try " + std::to_string(gFails) + "/" +
                 std::to_string(kFontRetryMaxTries) + ", retrying in " + std::to_string(delay / 1000) + "." +
                 std::to_string(delay % 1000 / 100) + " s");
        }
        if (why) *why = "no soundfont (" + s + ")";
        return false;
    };
    if (!gProvider) return fail("none configured");
    std::string path, pwhy;
    path = gProvider(&pwhy);
    if (path.empty()) return fail(pwhy.empty() ? "provider returned nothing" : pwhy);
    const auto t0 = std::chrono::steady_clock::now();
    // The path is UTF-8 (Qt's toStdString): through std::filesystem so a non-ASCII install directory opens on Windows too.
    std::ifstream in(std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())),
                     std::ios::binary);
    if (!in) return fail("cannot open " + path);
    std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.empty() || data.size() > size_t(INT32_MAX)) return fail("unreadable " + path);
    tsf* f = tsf_load_memory(data.data(), int(data.size()));
    if (!f) return fail("not a usable soundfont: " + path);
    gFont = f;
    gFails = 0;
    gMayRetry = false;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const size_t slash = path.find_last_of("/\\");
    char line[256];
    std::snprintf(line, sizeof line, "midi: soundfont loaded (%s, %zu bytes, %d presets, %.0f ms)",
                  path.substr(slash == std::string::npos ? 0 : slash + 1).c_str(), data.size(), tsf_get_presetcount(f),
                  ms);
    note(line);
    return true;
}

// Pre-render timing, reported at most every 5 s as a summary instead of a line per note.
struct RenderLog {
    std::mutex mu;
    int count = 0;
    double totalMs = 0, maxMs = 0;
    int64_t lastMs = 0;
    void add(double ms, size_t frames, int rate) {
        std::lock_guard<std::mutex> g(mu);
        count++;
        totalMs += ms;
        maxMs = std::max(maxMs, ms);
        const int64_t t = nowMs();
        if (lastMs == 0) lastMs = t;
        if (t - lastMs < 5000) return;
        char line[200];
        std::snprintf(line, sizeof line, "midi: pre-rendered %d clips in the last %.1f s (%.0f ms total, %.0f ms longest; last %.1f s of audio)",
                      count, double(t - lastMs) / 1000.0, totalMs, maxMs, double(frames) / rate);
        note(line);
        count = 0;
        totalMs = maxMs = 0;
        lastMs = t;
    }
};
RenderLog gRenderLog;

// The parsed event list, shared (read-only) by every voice playing the same file.
struct Score {
    tml_message* head = nullptr;
    unsigned lengthMs = 0;  // time of the last event (the end marker's, when it is kept)
    bool endMarked = false;  // the file's end-of-track marker is kept: its time is the loop point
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
    // a looping song restarts from its first event. At most kMidiMaxEventsPerRead events are applied per call: a file
    // with thousands of events on one timestamp is spread over the next reads (its time just slips by a few ms) instead
    // of stalling the mixer thread in one go.
    size_t read(int rate, size_t frames, float* out, bool loop) {
        if (rate != rate_) setRate(rate);
        size_t done = 0;
        int applied = 0;
        while (done < frames) {
            if (cur_) {
                const uint64_t at = uint64_t(cur_->time) * uint64_t(rate_) / 1000;
                if (at <= pos_) {
                    if (applied >= kMidiMaxEventsPerRead) {  // over budget: keep the audio flowing, apply the rest next read
                        done += render(out + done * 2, std::min(frames - done, kChunk));
                        continue;
                    }
                    apply(*cur_);
                    applied++;
                    cur_ = cur_->next;
                    continue;
                }
                done += render(out + done * 2, size_t(std::min<uint64_t>(frames - done, at - pos_)));
                continue;
            }
            // A looping song whose end marker was kept restarts right at the marker (its time is the loop point; whatever is
            // still ringing is cut, as at any loop). Otherwise: let the release tails ring out, then the song is over.
            if (loop && score_->endMarked && sinceRestart_ > 0) {
                restart();
                continue;
            }
            if (tailLeft_ < 0) tailLeft_ = int64_t(rate_) * kMidiTailMaxMs / 1000;
            if (tsf_active_voice_count(f_.get()) == 0 || tailLeft_ == 0) {
                if (!loop || sinceRestart_ == 0) break;  // a song with no length must not spin
                restart();
                continue;
            }
            const size_t n =
                render(out + done * 2, size_t(std::min<int64_t>({int64_t(frames - done), tailLeft_, int64_t(kChunk)})));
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
bool midiFontMayRetry() { return gMayRetry; }
void midiPrewarm() { (void)ensureFont(nullptr); }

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
    gFails = 0;
    gGaveUp = false;
    gNextTryMs = 0;
    gBackoffBaseMs = 1000;
    gMayRetry = false;
    gProvider = nullptr;
}

void setMidiRetryBackoffForTests(int baseMs) {
    std::lock_guard<std::mutex> g(gProviderMu);
    gBackoffBaseMs = baseMs;
}

std::shared_ptr<const Clip> decodeMidi(ByteSpan b, std::string* err, bool* unsupported, int outRate) {
    if (unsupported) *unsupported = false;
    if (outRate <= 0) outRate = kMidiRate;
    if (b.size() > kMidiMaxFileBytes) {
        refuse(err, unsupported, "midi: file too large (" + std::to_string(b.size()) + " bytes)", false);
        return nullptr;
    }
    auto score = std::make_shared<Score>();
    score->head = tml_load_memory(b.data(), int(b.size()));
    if (!score->head) {
        refuse(err, unsupported, "midi: not a valid MIDI file", false);
        return nullptr;
    }
    // The parser keeps the file's end-of-track marker (and tempo events) as messages with timestamps of their own. Only
    // channel messages sound, but the marker is also where a song ends: a looping file may end on an intentional rest.
    // So the marker's time is kept when it is at most kMidiEndRestMaxMs after the last sounding event; farther out it is
    // not music (vg's instrument notes carry one 20 s after a 0.5 s note, which would make them 20 s long) and the list is
    // cut after the last sounding event. Everything after the kept marker is dropped too. (The array is freed whole by
    // tml_free; the cut tail just becomes unreachable.)
    tml_message *lastSounding = nullptr, *endMarker = nullptr;
    for (tml_message* m = score->head; m; m = m->next) {
        if (m->type >= 0x80 && m->type < 0xf0) lastSounding = m;
        else if (m->type == TML_EOT) endMarker = m;
    }
    if (lastSounding) {
        if (endMarker && endMarker->time >= lastSounding->time && endMarker->time - lastSounding->time <= kMidiEndRestMaxMs) {
            endMarker->next = nullptr;
            score->endMarked = true;
        } else {
            lastSounding->next = nullptr;
        }
    }
    int channels = 0, programs = 0;
    unsigned first = 0;
    tml_get_info(score->head, &channels, &programs, &score->notes, &first, &score->lengthMs);
    if (score->notes <= 0) {
        refuse(err, unsupported, "midi: no notes", false);
        return nullptr;
    }
    if (score->lengthMs > kMidiMaxMusicMs) {
        refuse(err, unsupported, "midi: implausibly long (" + std::to_string(score->lengthMs / 1000) + " s)", false);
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
    const auto t0 = std::chrono::steady_clock::now();
    TsfPtr f = copyFont();
    if (!f) {
        refuse(err, unsupported, "midi: out of memory", false);
        return nullptr;
    }
    MidiPlayer p(score, std::move(f));
    c->rate = outRate;
    const size_t cap = size_t(kMidiPreRenderMaxMs + kMidiTailMaxMs) * size_t(outRate) / 1000;
    std::vector<float> buf(kChunk * 2);
    for (size_t total = 0; total < cap;) {
        const size_t n = p.read(outRate, kChunk, buf.data(), false);
        c->samples.insert(c->samples.end(), buf.begin(), buf.begin() + long(n) * 2);
        total += n;
        if (n < kChunk) break;
    }
    // Trim the near-silent end (the tail render stops at the last voice, but a long release can end quietly).
    size_t keep = c->samples.size();
    while (keep >= 2 && std::abs(c->samples[keep - 1]) < 1e-5f && std::abs(c->samples[keep - 2]) < 1e-5f) keep -= 2;
    // A kept end marker is the clip's real length (a looping clip needs its rest): never trim below it.
    if (score->endMarked) {
        const size_t want = std::min(c->samples.size(), size_t(score->lengthMs) * size_t(outRate) / 1000 * 2);
        keep = std::max(keep, want);
    }
    c->samples.resize(keep);
    // A looping voice wraps at the song's length, not after the release tail the one-shot rendering carries.
    if (const size_t loopAt = size_t(score->lengthMs) * size_t(outRate) / 1000; loopAt > 0 && loopAt < c->frames())
        c->loopFrames = loopAt;
    if (c->samples.empty()) {
        refuse(err, unsupported, "midi: rendered silence (no instrument for its programs in the soundfont?)", false);
        return nullptr;
    }
    gRenderLog.add(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                   c->frames(), outRate);
    return c;
}

#else  // !FUGUE_HAVE_MIDI

bool midiDecoder() { return false; }
bool midiFontMayRetry() { return false; }
void midiPrewarm() {}
void setMidiSoundfontProvider(MidiSoundfontProvider) {}
void resetMidiForTests() {}
void setMidiRetryBackoffForTests(int) {}
std::shared_ptr<const Clip> decodeMidi(ByteSpan, std::string* err, bool* unsupported, int) {
    if (err) *err = "midi (built without FUGUE_MIDI)";
    if (unsupported) *unsupported = true;
    return nullptr;
}
#endif

}  // namespace fugue::audio
