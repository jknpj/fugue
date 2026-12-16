// MIDI playback: Standard MIDI Files rendered by TinySoundFont (audio/third_party/tsf.h + tml.h) from a General MIDI
// soundfont. Built when FUGUE_HAVE_MIDI is set (CMake option FUGUE_MIDI: ON on Android, OFF elsewhere); otherwise
// decodeMidi() refuses the container as unsupported, exactly as before.
//
// - Soundfont: found through a provider the platform installs (Android copies its APK asset to app storage), asked on
//   the first MIDI clip and never from startup. The font is decoded to float once and shared by every voice (tsf_copy).
//   A failure is retried with a bounded backoff (kFontRetryMaxTries tries over about a minute), because the usual causes
//   (a full disk while copying the asset, a half-written file) clear up; "no provider installed" is final at once. While
//   it is unavailable every MIDI clip is refused as unsupported (silent) and midiFontMayRetry() says it is worth asking
//   again, so the Player does not cache that refusal.
// - Files of at most kMidiPreRenderMaxMs of music (every vg instrument note) are rendered to PCM at decode time, at the
//   output rate the caller passes (no second resample in the mixer). Longer ones (the 4-minute Christmas lobby tune) are
//   Streams that render on demand, one synth state per voice, and loop by rewinding to the first event.
// - Hostile files: input larger than kMidiMaxFileBytes or longer than kMidiMaxMusicMs is refused; the vendored tml.h is
//   patched against absurd track lengths and failed allocations; a Stream applies at most kMidiMaxEventsPerRead events per
//   read and carries the rest over.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include "audio/clip.h"

namespace fugue::audio {

constexpr int kMidiRate = 44100;                    // default render rate when the caller does not say
constexpr unsigned kMidiPreRenderMaxMs = 8000;      // longest file rendered to PCM (8 s = 3 MB of float stereo at 48 kHz)
constexpr int kMidiTailMaxMs = 3000;                // release tail rendered after the last event
constexpr size_t kMidiMaxFileBytes = size_t(1) << 20;  // vg's largest .mid is 46 KB
constexpr unsigned kMidiMaxMusicMs = 20u * 60u * 1000u;
constexpr int kMidiMaxEventsPerRead = 2048;
constexpr unsigned kMidiEndRestMaxMs = 2000;  // a rest after the last note up to this long is part of the song
constexpr int kFontRetryMaxTries = 6;

// Returns the path of an SF2/SF3 file, or "" (with `why` set) when there is none.
using MidiSoundfontProvider = std::function<std::string(std::string* why)>;
void setMidiSoundfontProvider(MidiSoundfontProvider p);

bool midiDecoder();  // this build plays MIDI
// `outRate` is the rate a pre-rendered clip is made at (0 = kMidiRate); streams render at whatever the mixer asks.
std::shared_ptr<const Clip> decodeMidi(ByteSpan b, std::string* err, bool* unsupported, int outRate = 0);
// Loads the soundfont now if it is not loaded (blocking; the Player calls it from its MIDI worker as soon as the first
// MIDI resource arrives, so the load overlaps the file transfer instead of delaying the first note).
void midiPrewarm();
// True while the last refusal was "no soundfont (yet)" and a later attempt may succeed: do not cache it as final.
bool midiFontMayRetry();

#ifndef __ANDROID__
// Desktop soundfont delivery. The font ships next to the executable (not as a Qt resource: that would put 3.3 MB in the
// binary and map it again on load, and the licence texts must be visible files beside it anyway): <exeDir>/midi/ (Windows
// package, build tree), <exeDir>/../share/fugue/midi/ (Linux prefix, AppImage, Flatpak), <exeDir>/../Resources/midi/ (macOS
// bundle). FUGUE_SOUNDFONT=<file> overrides all of them with any SF2/SF3. Returns the first that exists, else "" with
// *why listing where it looked.
std::string findDesktopSoundfont(const std::string& exeDir, std::string* why);
// Installs findDesktopSoundfont as the provider. Safe to call more than once; the font is still only read at the first MIDI clip.
void installDesktopMidiSoundfont(const std::string& exeDir);
#endif

// Forget the loaded font and every piece of retry state (tests swap fonts and providers).
void resetMidiForTests();
// Base delay of the font retry backoff (doubles per failure, capped at 30 s); tests set 0.
void setMidiRetryBackoffForTests(int baseMs);

}  // namespace fugue::audio
