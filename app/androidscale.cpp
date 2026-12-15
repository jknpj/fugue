// Android-only: fit-to-screen scaling before QApplication. See app/androidscale.h.
#include "app/androidscale.h"

#ifdef Q_OS_ANDROID
#include <QByteArray>
#include <QGuiApplication>
#include <QJniObject>
#include <QScreen>
#include <QString>
#include <algorithm>
#include <cmath>
#include "app/androiddiag.h"
#include "shell/androidcontrols.h"

namespace fugue::app {
namespace {

// The design baseline the vgstation world skin is laid out in: mainwindow 640x440 plus menu bar/status strip (its pane
// mapwindow.map is 640x480). Every world skin fits at or below this.
constexpr double kDesignW = 640.0;
constexpr double kDesignH = 480.0;
constexpr double kMinFactor = 0.35;

struct FitState {
    bool measured = false;
    int pxW = 0;
    int pxH = 0;
    double density = 0.0;
    double logicalW = 0.0;
    double logicalH = 0.0;
    double fit = 1.0;
};
FitState g_fit;

}  // namespace

void androidApplyFitScale() {
    const QByteArray preset = qgetenv("QT_SCALE_FACTOR");
    if (!preset.isEmpty()) {
        bool ok = false;
        const double value = preset.toDouble(&ok);
        g_fit.fit = ok && value > 0 ? value : 1.0;
        androidDiagCheckpoint(QStringLiteral("[android] scale setup: QT_SCALE_FACTOR=%1 preset by environment; not overridden")
                                  .arg(QString::fromLatin1(preset)));
        return;
    }

    int pxW = 0, pxH = 0;
    double density = 0.0;
    bool ok = false;
    // ActivityThread.currentApplication() is available before QApplication and avoids depending on Qt's platform globals.
    // Resources.getDisplayMetrics() matches the density Qt's Android platform plugin reads (DisplayMetrics.density).
    QJniObject app = QJniObject::callStaticObjectMethod("android/app/ActivityThread", "currentApplication",
                                                       "()Landroid/app/Application;");
    if (app.isValid() && app.object()) {
        QJniObject res = app.callObjectMethod("getResources", "()Landroid/content/res/Resources;");
        if (res.isValid() && res.object()) {
            QJniObject dm = res.callObjectMethod("getDisplayMetrics", "()Landroid/util/DisplayMetrics;");
            if (dm.isValid() && dm.object()) {
                pxW = dm.getField<int>("widthPixels");
                pxH = dm.getField<int>("heightPixels");
                density = double(dm.getField<float>("density"));
                ok = pxW > 0 && pxH > 0 && density > 0.0;
            }
        }
    }
    if (!ok) {
        androidDiagCheckpoint(QStringLiteral("[android] scale setup: display metrics unavailable; QT_SCALE_FACTOR left unset"));
        return;
    }

    // The activity is sensorLandscape, but orient by longest/shortest side so a pre-rotation reading is still landscape.
    const double logicalW = double(std::max(pxW, pxH)) / density;
    const double logicalH = double(std::min(pxW, pxH)) / density;
    const double stripDp = double(shell::kAndroidStripDp);
    double fit = std::min({1.0, logicalW / kDesignW, (logicalH - stripDp) / kDesignH});
    fit = std::clamp(fit, kMinFactor, 1.0);
    // Round down to the 4 decimals written to the environment so the scale never exceeds the computed fit.
    fit = std::floor(fit * 10000.0) / 10000.0;

    g_fit.measured = true;
    g_fit.pxW = pxW;
    g_fit.pxH = pxH;
    g_fit.density = density;
    g_fit.logicalW = logicalW;
    g_fit.logicalH = logicalH;
    g_fit.fit = fit;

    qputenv("QT_SCALE_FACTOR", QByteArray::number(fit, 'f', 4));
    // Qt 6 does not round global scale factors, but keep the policy explicit if nothing else asked for one.
    if (qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR_ROUNDING_POLICY"))
        qputenv("QT_SCALE_FACTOR_ROUNDING_POLICY", "PassThrough");

    androidDiagCheckpoint(QStringLiteral("[android] scale setup: display px=%1x%2 density=%3 logical=%4x%5 "
                                         "design=640x480 stripDp=56 fit=%6 QT_SCALE_FACTOR=%7")
                              .arg(pxW)
                              .arg(pxH)
                              .arg(density, 0, 'f', 3)
                              .arg(logicalW, 0, 'f', 1)
                              .arg(logicalH, 0, 'f', 1)
                              .arg(fit, 0, 'f', 4)
                              .arg(fit, 0, 'f', 4));
}

void androidLogFitScale() {
    QScreen* scr = QGuiApplication::primaryScreen();
    if (!scr) {
        androidDiagCheckpoint(QStringLiteral("[android] scale active: no primary screen"));
        return;
    }
    const QRect g = scr->geometry();
    const QRect a = scr->availableGeometry();
    const double factor = shell::androidScaleFactor();
    if (g_fit.measured) {
        const double expectedW = g_fit.logicalW / g_fit.fit;
        const double expectedH = g_fit.logicalH / g_fit.fit;
        const bool honored = std::abs(g.width() - expectedW) <= 2.0 && std::abs(g.height() - expectedH) <= 2.0;
        androidDiagCheckpoint(QStringLiteral("[android] scale active: screen=%1x%2 avail=%3x%4@%5,%6 dpr=%7 "
                                             "logicalDpi=%8 expected=%9x%10 factor=%11 honored=%12 stripLogical=%13")
                                  .arg(g.width())
                                  .arg(g.height())
                                  .arg(a.width())
                                  .arg(a.height())
                                  .arg(a.x())
                                  .arg(a.y())
                                  .arg(scr->devicePixelRatio(), 0, 'f', 3)
                                  .arg(scr->logicalDotsPerInch(), 0, 'f', 1)
                                  .arg(expectedW, 0, 'f', 1)
                                  .arg(expectedH, 0, 'f', 1)
                                  .arg(factor, 0, 'f', 4)
                                  .arg(honored ? 1 : 0)
                                  .arg(shell::androidLogicalPx(shell::kAndroidStripDp)));
    } else {
        androidDiagCheckpoint(QStringLiteral("[android] scale active: screen=%1x%2 avail=%3x%4@%5,%6 dpr=%7 "
                                             "logicalDpi=%8 factor=%9 stripLogical=%10")
                                  .arg(g.width())
                                  .arg(g.height())
                                  .arg(a.width())
                                  .arg(a.height())
                                  .arg(a.x())
                                  .arg(a.y())
                                  .arg(scr->devicePixelRatio(), 0, 'f', 3)
                                  .arg(scr->logicalDotsPerInch(), 0, 'f', 1)
                                  .arg(factor, 0, 'f', 4)
                                  .arg(shell::androidLogicalPx(shell::kAndroidStripDp)));
    }
}

}  // namespace fugue::app
#endif
