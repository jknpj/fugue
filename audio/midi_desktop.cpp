// Where the desktop build finds its MIDI soundfont (see midi.h). Qt-free and pure, so a host test resolves the font through
// exactly the code the application runs.
#include "audio/midi.h"
#ifndef __ANDROID__
#include <filesystem>
#include <vector>
#include "fugue_env.h"

namespace fugue::audio {
namespace {
std::filesystem::path utf8Path(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string utf8String(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}
}  // namespace

std::string findDesktopSoundfont(const std::string& exeDir, std::string* why) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    if (auto e = fugueEnv("SOUNDFONT"); e && !e->empty()) candidates.push_back(utf8Path(*e));
    const fs::path dir = utf8Path(exeDir);
    candidates.push_back(dir / "midi" / "fugue-gm.sf3");
    candidates.push_back(dir / ".." / "share" / "fugue" / "midi" / "fugue-gm.sf3");
    candidates.push_back(dir / ".." / "Resources" / "midi" / "fugue-gm.sf3");
    std::string looked;
    for (const fs::path& c : candidates) {
        std::error_code ec;
        if (fs::is_regular_file(c, ec)) return utf8String(c.lexically_normal());
        looked += (looked.empty() ? "" : ", ") + utf8String(c.lexically_normal());
    }
    if (why) *why = "fugue-gm.sf3 not found (looked in " + looked + ")";
    return {};
}

void installDesktopMidiSoundfont(const std::string& exeDir) {
    setMidiSoundfontProvider([exeDir](std::string* why) { return findDesktopSoundfont(exeDir, why); });
}
}  // namespace fugue::audio
#endif
