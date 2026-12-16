// Android-only window metrics/window-fill/fullscreen helpers. Desktop does not compile this.
#pragma once
#include <QtGlobal>

#ifdef Q_OS_ANDROID
class QWidget;

namespace fugue::app {

// Reads the Android usable window metrics/insets before QApplication for window-fill/logging. The policy is native
// logical density: QT_SCALE_FACTOR is left unset (factor 1.0) so the world skin's anchored panes fill the window at
// legible native font/map sizes. The game runs immersive fullscreen, so the usable area is the full display minus the
// display cutout only (status/navigation bars are hidden, not reserved). An explicitly set QT_SCALE_FACTOR is never
// overridden. Logs metrics through androidDiagCheckpoint.
void androidApplyFitScale();

// After QApplication: logs the Qt screen geometry/available geometry, device pixel ratio and the expected available
// logical size so a phone log shows whether QT_SCALE_FACTOR took effect and whether availableGeometry matches.
void androidLogFitScale();

// Applies immersive sticky fullscreen to the Android activity (hides status/navigation bars; swipe reveals them
// transiently) and logs one `[android] fullscreen applied (path=...)` line. Safe to call repeatedly.
void androidApplyFullscreen(const char* why);

// Applies fullscreen now and re-applies when the application becomes active again. Activity resume/window-focus
// reassertion is also handled in FugueActivity (Java). Connections are parented to the window.
void androidKeepFullscreen(QWidget* window);

// Sizes/moves an Android top-level QWidget to the usable screen geometry (Qt QScreen::availableGeometry, clamped to the
// usable logical size computed before QApplication) and logs before/after geometry. Used instead of showMaximized(),
// which does not fill the window on Android Qt Widgets.
void androidFillWindow(QWidget* window, const char* why);

// Fills `window` now and re-applies on QScreen available/geometry changes and shortly after show (layout settling).
// Connections are parented to the window so they disappear with it.
void androidKeepWindowFilled(QWidget* window);

}  // namespace fugue::app
#endif
