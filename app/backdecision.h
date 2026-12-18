// Back on Android, as a pure decision (no Qt, no JNI) so it is tested on the host. The activity asks native code on every Back /
// gesture-back; the answer says who gets it:
//   - the "Disconnect and quit?" confirmation, if it is open (Back = Cancel);
//   - a browser popup sheet, if one is open (Back closes it, as before);
//   - otherwise, while the game screen is up, a NEW confirmation: Back must not finish the activity mid-session (bug report #38:
//     a gesture-back during play ended the app, and the session log then said "closed by the client");
//   - otherwise (the start dialog, nothing connected) Pass: the activity's default, which finishes it. That is the behaviour the
//     start dialog has always had, and leaving the app from there is what Back means.
#pragma once

namespace fugue::app {

enum class BackDecision { Pass, ClosePopup, CancelConfirm, ConfirmQuit };

constexpr BackDecision decideBack(bool popupOpen, bool confirmOpen, bool gameActive) {
    if (confirmOpen) return BackDecision::CancelConfirm;
    if (popupOpen) return BackDecision::ClosePopup;
    if (gameActive) return BackDecision::ConfirmQuit;
    return BackDecision::Pass;
}

constexpr const char* backDecisionName(BackDecision d) {
    switch (d) {
        case BackDecision::Pass: return "pass to the activity (it finishes)";
        case BackDecision::ClosePopup: return "close the top popup";
        case BackDecision::CancelConfirm: return "cancel the quit confirmation";
        case BackDecision::ConfirmQuit: return "ask 'Disconnect and quit?'";
    }
    return "?";
}

}  // namespace fugue::app