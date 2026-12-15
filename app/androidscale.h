// Android-only uniform fit-to-screen scaling for the desktop-sized skin (640x480 baseline). Desktop does not compile this.
#pragma once
#include <QtGlobal>

#ifdef Q_OS_ANDROID
class QWidget;

namespace fugue::app {

// Reads the Android usable window metrics/insets before QApplication and sets QT_SCALE_FACTOR so the 640x480 skin
// baseline plus the reserved bottom movement strip fits the usable window area (excluding status/navigation/gesture
// bars). An explicitly set QT_SCALE_FACTOR is never overridden. Logs metrics/factor through androidDiagCheckpoint.
void androidApplyFitScale();

// After QApplication: logs the Qt screen geometry/available geometry, device pixel ratio and the expected available
// logical size so a phone log shows whether QT_SCALE_FACTOR took effect and whether availableGeometry matches.
void androidLogFitScale();

// Sizes/moves an Android top-level QWidget to the usable screen geometry (Qt QScreen::availableGeometry, clamped to the
// usable logical size computed before QApplication) and logs before/after geometry. Used instead of showMaximized(),
// which does not fill the window on Android Qt Widgets.
void androidFillWindow(QWidget* window, const char* why);

// Fills `window` now and re-applies on QScreen available/geometry changes and shortly after show (layout settling).
// Connections are parented to the window so they disappear with it.
void androidKeepWindowFilled(QWidget* window);

}  // namespace fugue::app
#endif
