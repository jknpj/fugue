// Android-only uniform fit-to-screen scaling for the desktop-sized skin (640x480 baseline). Desktop does not compile this.
#pragma once
#include <QtGlobal>

#ifdef Q_OS_ANDROID
namespace fugue::app {

// Reads the Android display metrics before QApplication and sets QT_SCALE_FACTOR so the 640x480 skin baseline plus the
// reserved bottom movement strip fits the landscape screen. An explicitly set QT_SCALE_FACTOR is never overridden.
// Logs the measured metrics/factor through androidDiagCheckpoint (fugue.log).
void androidApplyFitScale();

// After QApplication: logs the Qt screen geometry/available geometry, device pixel ratio and the expected scaled screen
// so a phone log shows whether QT_SCALE_FACTOR took effect.
void androidLogFitScale();

}  // namespace fugue::app
#endif
