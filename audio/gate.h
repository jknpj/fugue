// Output gate: whether a device sink should be producing sound right now. Pure logic (no Qt, no Android), so the
// app-state -> pause/resume decisions are unit-tested on the host; androidsink.cpp consults it on every write.
//
// - App state: Qt::ApplicationState as an int (Suspended 0, Hidden 1, Inactive 2, Active 4). Only Active plays; the
//   app glue (app/androidaudio.cpp) forwards QGuiApplication::applicationStateChanged. Default is Active, so a platform
//   that never reports a state (every desktop) is never gated.
// - Focus: a transient audio-focus loss (phone call, alarm) pauses output while the app stays in the foreground.
//   A permanent loss or a duck request is deliberately ignored (the system ducks a game by itself).
// - Focus hook: a function the platform glue installs so the Qt-free sink can acquire/abandon audio focus.
#pragma once
#include <atomic>

namespace fugue::audio {

constexpr int kAppSuspended = 0, kAppHidden = 1, kAppInactive = 2, kAppActive = 4;

enum class OutputStep { Keep, Pause, Resume };
// What a sink that is `running` (stream started) must do when the gate says `shouldPlay`.
constexpr OutputStep nextStep(bool running, bool shouldPlay) {
    return running == shouldPlay ? OutputStep::Keep : (shouldPlay ? OutputStep::Resume : OutputStep::Pause);
}

class PlayGate {
public:
    using FocusFn = bool (*)(bool acquire);  // true = request focus (returns granted), false = abandon

    static PlayGate& instance();

    void setAppState(int qtState) { active_ = qtState == kAppActive; }
    void setFocusLost(bool lost) { focusLost_ = lost; }
    bool appActive() const { return active_; }
    bool focusLost() const { return focusLost_; }
    bool shouldPlay() const { return active_ && !focusLost_; }
    // Why output is gated, for the log ("" when it is not).
    const char* reason() const { return !active_ ? "app not active" : focusLost_ ? "audio focus lost" : ""; }

    void setFocusHook(FocusFn f) { hook_ = f; }
    FocusFn focusHook() const { return hook_; }

private:
    std::atomic<bool> active_{true}, focusLost_{false};
    std::atomic<FocusFn> hook_{nullptr};
};

}  // namespace fugue::audio
