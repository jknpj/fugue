#include "shell/compactmode.h"
#include <QByteArray>
#include <QSettings>
#include <algorithm>
#include <atomic>
#include <mutex>

namespace fugue::shell::compact {
namespace {
struct State {
    std::mutex mu;
    QString path;  // empty: in memory only
    Setting setting = Setting::Auto;
    bool collapsed = false;
    double restore = 50;
};
State& state() {
    static State* s = new State;  // never destroyed: read from the GUI thread during shutdown
    return *s;
}
int forcedFromEnv() {
    const QByteArray v = qgetenv("FUGUE_COMPACT");
    if (v == "1") return 1;
    if (v == "0") return 0;
    return -1;
}
void save(State& s) {
    if (s.path.isEmpty()) return;
    QSettings f(s.path, QSettings::IniFormat);
    f.setValue(QStringLiteral("compact/mode"), s.setting == Setting::Off ? QStringLiteral("off") : QStringLiteral("auto"));
    f.setValue(QStringLiteral("compact/statusCollapsed"), s.collapsed);
    f.setValue(QStringLiteral("compact/statusRestorePct"), s.restore);
}
}  // namespace

bool decide(bool available, int forced, Setting setting, QSizeF usable) {
    if (forced == 1) return true;
    if (forced == 0 || !available || setting == Setting::Off) return false;
    return usable.height() < kMaxHeightDp || usable.width() < kMaxWidthDp;
}

bool available() {
#ifdef Q_OS_ANDROID
    return true;
#else
    return forcedFromEnv() != -1;
#endif
}

void init(const QString& settingsPath) {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.path = settingsPath;
    if (settingsPath.isEmpty()) return;
    QSettings f(settingsPath, QSettings::IniFormat);
    s.setting = f.value(QStringLiteral("compact/mode")).toString() == QStringLiteral("off") ? Setting::Off : Setting::Auto;
    s.collapsed = f.value(QStringLiteral("compact/statusCollapsed"), false).toBool();
    s.restore = std::clamp(f.value(QStringLiteral("compact/statusRestorePct"), 50.0).toDouble(), 0.0, 100.0);
}

Setting setting() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.setting;
}
void setSetting(Setting v) {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.setting = v;
    save(s);
}
std::atomic<bool> g_pages{false};
bool pagesActive() { return g_pages.load(); }
std::atomic<bool> g_statusOffered{false};
bool pagesStatusOffered() { return g_statusOffered.load(); }
void setPagesStatusOffered(bool on) { g_statusOffered.store(on); }
void setPagesActive(bool on) { g_pages.store(on); }
bool active(QSizeF usable) { return decide(available(), forcedFromEnv(), setting(), usable); }

bool statusCollapsed() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.collapsed;
}
void setStatusCollapsed(bool v) {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.collapsed = v;
    save(s);
}
double statusRestorePct() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.restore;
}
void setStatusRestorePct(double pct) {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.restore = std::clamp(pct, 0.0, 100.0);
    save(s);
}

}  // namespace fugue::shell::compact
