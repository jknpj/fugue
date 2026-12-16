// MIDI playback: Standard MIDI Files rendered by TinySoundFont (audio/third_party/tsf.h + tml.h, MIT) from a
// General MIDI soundfont. Built when FUGUE_HAVE_MIDI is set (CMake option FUGUE_MIDI: ON on Android, OFF elsewhere);
// otherwise decodeMidi() refuses the container as unsupported, exactly as before.
//
// - Soundfont: found through a provider the platform installs (Android copies its APK asset to app storage), asked ONCE,
//   on the first MIDI clip, from the decoder thread: startup never pays for it. No provider, or one that fails, logs
//   "midi: no soundfont (...)" once and every MIDI clip is then refused as unsupported (silent).
//   The font is decoded to float once and shared by every voice (tsf_copy).
// - Short files (<= kPreRenderMaxMs of music, which is every vg instrument note) are rendered to PCM at decode time, like
//   a Vorbis/WAV clip: a song fires many notes a second and the mixer then only copies samples. Longer files (the
//   4-minute Christmas lobby tune) are Streams that render on demand, one synth state per voice, and loop by rewinding
//   to the first message.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include "audio/clip.h"

namespace fugue::audio {

constexpr int kMidiRate = 44100;              // pre-rendered clips; a Stream renders at the mixer's own rate
constexpr unsigned kMidiPreRenderMaxMs = 30000;  // longest file rendered to PCM (30 s ~ 10.6 MB of float stereo)
constexpr int kMidiTailMaxMs = 4000;          // release tail rendered after the last event

// Returns the path of an SF2/SF3 file, or "" (with `why` set) when there is none.
using MidiSoundfontProvider = std::function<std::string(std::string* why)>;
void setMidiSoundfontProvider(MidiSoundfontProvider p);

bool midiDecoder();  // this build plays MIDI
std::shared_ptr<const Clip> decodeMidi(ByteSpan b, std::string* err, bool* unsupported);

// Forget the loaded font and the "asked already" state (tests swap fonts and providers).
void resetMidiForTests();

}  // namespace fugue::audio
