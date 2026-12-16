#include "audio/note.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <chrono>
#include <map>
#include <mutex>

namespace fugue::audio {

namespace {
std::mutex mu;
std::FILE* file = nullptr;
std::string path;
}  // namespace

bool setNoteFile(const std::string& p, std::string* err) {
    std::lock_guard<std::mutex> g(mu);
    if (file) {
        std::fclose(file);
        file = nullptr;
    }
    path.clear();
    if (p.empty()) return true;
    file = std::fopen(p.c_str(), "w");
    if (!file) {
        if (err) *err = "open " + p + ": " + std::strerror(errno);
        return false;
    }
    path = p;
    return true;
}

std::string noteFile() {
    std::lock_guard<std::mutex> g(mu);
    return path;
}

void note(const std::string& line) {
    std::lock_guard<std::mutex> g(mu);
    std::fprintf(stderr, "[audio] %s\n", line.c_str());
    if (!file) return;
    std::time_t t = std::time(nullptr);
    char ts[32] = "";
    std::tm tm{};
#if defined(_WIN32)
    bool ok = localtime_s(&tm, &t) == 0;
#else
    bool ok = localtime_r(&t, &tm) != nullptr;
#endif
    if (ok) std::strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
    std::fprintf(file, "%s %s\n", ts, line.c_str());
    std::fflush(file);
}

void noteLimited(const std::string& key, const std::string& line, int64_t minIntervalMs) {
    struct Slot {
        int64_t lastMs = -1;
        int suppressed = 0;
    };
    static std::mutex limitMu;
    static std::map<std::string, Slot> slots;
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    int more = 0;
    {
        std::lock_guard<std::mutex> g(limitMu);
        Slot& s = slots[key];
        if (s.lastMs >= 0 && now - s.lastMs < minIntervalMs) {
            s.suppressed++;
            return;
        }
        more = s.suppressed;
        s.suppressed = 0;
        s.lastMs = now;
    }
    note(more ? line + " (+" + std::to_string(more) + " more)" : line);
}

}  // namespace fugue::audio
