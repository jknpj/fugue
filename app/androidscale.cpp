// Android-only: inset-aware fit-to-screen scaling before QApplication, and explicit window fill. See app/androidscale.h.
#include "app/androidscale.h"

#ifdef Q_OS_ANDROID
#include <QByteArray>
#include <QGuiApplication>
#include <QJniObject>
#include <QPointer>
#include <QScreen>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <QWindow>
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
constexpr double kMinFactor = 0.25;

struct FitState {
    bool measured = false;
    int usablePxW = 0, usablePxH = 0;  // oriented landscape: longest/shortest side
    int fullPxW = 0, fullPxH = 0;
    int insetL = 0, insetT = 0, insetR = 0, insetB = 0;
    int contentW = 0, contentH = 0;
    double density = 0.0;
    double logicalW = 0.0, logicalH = 0.0;  // usable dp (longest/shortest side)
    double fullLogicalW = 0.0, fullLogicalH = 0.0;
    double fit = 1.0;
    QString path;
};
FitState g_fit;

struct AndroidMetrics {
    int usableW = 0, usableH = 0;
    int fullW = 0, fullH = 0;
    double density = 0.0;
    int insetL = 0, insetT = 0, insetR = 0, insetB = 0;
    int contentW = 0, contentH = 0;
    QString path;
};

AndroidMetrics readAndroidMetrics() {
    AndroidMetrics m;
    QString text;
    // Java helper finds QtActivity through QtNative.activity() (app class, reflection allowed) with ActivityThread
    // fallbacks, and uses WindowMetrics/WindowInsets on API 30+ with a DisplayMetrics fallback on older devices.
    QJniObject result = QJniObject::callStaticObjectMethod("io/github/toomykins/fugue/FugueAndroidMetrics",
                                                         "usableMetrics", "()Ljava/lang/String;");
    if (result.isValid() && result.object()) text = result.toString();
    if (!text.isEmpty()) {
        const QStringList parts = text.split(',');
        if (parts.size() >= 12) {
            m.usableW = parts.at(0).toInt();
            m.usableH = parts.at(1).toInt();
            m.fullW = parts.at(2).toInt();
            m.fullH = parts.at(3).toInt();
            m.density = parts.at(4).toDouble();
            m.insetL = parts.at(5).toInt();
            m.insetT = parts.at(6).toInt();
            m.insetR = parts.at(7).toInt();
            m.insetB = parts.at(8).toInt();
            m.contentW = parts.at(9).toInt();
            m.contentH = parts.at(10).toInt();
            m.path = parts.at(11);
            if (m.usableW > 0 && m.usableH > 0 && m.density > 0.0 && m.fullW > 0 && m.fullH > 0) return m;
        }
    }
    // Fallback if the Java helper class is unavailable: full DisplayMetrics (same as the old code; no inset knowledge).
    QJniObject app = QJniObject::callStaticObjectMethod("android/app/ActivityThread", "currentApplication",
                                                       "()Landroid/app/Application;");
    if (app.isValid() && app.object()) {
        QJniObject res = app.callObjectMethod("getResources", "()Landroid/content/res/Resources;");
        if (res.isValid() && res.object()) {
            QJniObject dm = res.callObjectMethod("getDisplayMetrics", "()Landroid/util/DisplayMetrics;");
            if (dm.isValid() && dm.object()) {
                m.fullW = m.usableW = dm.getField<int>("widthPixels");
                m.fullH = m.usableH = dm.getField<int>("heightPixels");
                m.density = double(dm.getField<float>("density"));
                m.path = QStringLiteral("displaymetrics-cpp-fallback");
                if (m.usableW > 0 && m.usableH > 0 && m.density > 0.0) return m;
            }
        }
    }
    return {};
}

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

    const AndroidMetrics m = readAndroidMetrics();
    if (m.usableW <= 0 || m.usableH <= 0 || m.fullW <= 0 || m.fullH <= 0 || m.density <= 0.0) {
        androidDiagCheckpoint(QStringLiteral("[android] scale setup: display/window metrics unavailable; QT_SCALE_FACTOR left unset"));
        return;
    }

    // The activity is sensorLandscape, but orient by longest/shortest side so a pre-rotation reading is still landscape.
    const int usableW = std::max(m.usableW, m.usableH);
    const int usableH = std::min(m.usableW, m.usableH);
    const int fullW = std::max(m.fullW, m.fullH);
    const int fullH = std::min(m.fullW, m.fullH);
    const double logicalW = double(usableW) / m.density;
    const double logicalH = double(usableH) / m.density;
    const double fullLogicalW = double(fullW) / m.density;
    const double fullLogicalH = double(fullH) / m.density;
    const double stripDp = double(shell::kAndroidStripDp);
    double fit = std::min({1.0, logicalW / kDesignW, (logicalH - stripDp) / kDesignH});
    fit = std::clamp(fit, kMinFactor, 1.0);
    // Round down to the 4 decimals written to the environment so the scale never exceeds the computed fit.
    fit = std::floor(fit * 10000.0) / 10000.0;

    g_fit.measured = true;
    g_fit.usablePxW = usableW;
    g_fit.usablePxH = usableH;
    g_fit.fullPxW = fullW;
    g_fit.fullPxH = fullH;
    g_fit.insetL = m.insetL;
    g_fit.insetT = m.insetT;
    g_fit.insetR = m.insetR;
    g_fit.insetB = m.insetB;
    g_fit.contentW = m.contentW;
    g_fit.contentH = m.contentH;
    g_fit.density = m.density;
    g_fit.logicalW = logicalW;
    g_fit.logicalH = logicalH;
    g_fit.fullLogicalW = fullLogicalW;
    g_fit.fullLogicalH = fullLogicalH;
    g_fit.fit = fit;
    g_fit.path = m.path;

    qputenv("QT_SCALE_FACTOR", QByteArray::number(fit, 'f', 4));
    // Qt 6 does not round global scale factors, but keep the policy explicit if nothing else asked for one.
    if (qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR_ROUNDING_POLICY"))
        qputenv("QT_SCALE_FACTOR_ROUNDING_POLICY", "PassThrough");

    androidDiagCheckpoint(
        QStringLiteral("[android] scale setup: path=%1 fullPx=%2x%3 usablePx=%4x%5 insets=%6,%7,%8,%9 content=%10x%11 "
                       "density=%12 usableDp=%13x%14 fullDp=%15x%16 design=640x480 stripDp=56 fit=%17 QT_SCALE_FACTOR=%18")
            .arg(m.path)
            .arg(fullW)
            .arg(fullH)
            .arg(usableW)
            .arg(usableH)
            .arg(m.insetL)
            .arg(m.insetT)
            .arg(m.insetR)
            .arg(m.insetB)
            .arg(m.contentW)
            .arg(m.contentH)
            .arg(m.density, 0, 'f', 3)
            .arg(logicalW, 0, 'f', 1)
            .arg(logicalH, 0, 'f', 1)
            .arg(fullLogicalW, 0, 'f', 1)
            .arg(fullLogicalH, 0, 'f', 1)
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
        const double expectedFullW = g_fit.fullLogicalW / g_fit.fit;
        const double expectedFullH = g_fit.fullLogicalH / g_fit.fit;
        const bool honored =
            std::abs(a.width() - expectedW) <= 2.0 && std::abs(a.height() - expectedH) <= 2.0;
        androidDiagCheckpoint(QStringLiteral("[android] scale active: screen=%1x%2@%3,%4 avail=%5x%6@%7,%8 dpr=%9 "
                                             "logicalDpi=%10 factor=%11 stripLogical=%12 path=%13 usablePx=%14x%15 "
                                             "fullPx=%16x%17 insets=%18,%19,%20,%21 content=%22x%23 usableDp=%24x%25 "
                                             "expectedAvail=%26x%27 expectedFull=%28x%29 honoredAvail=%30")
                                  .arg(g.width())
                                  .arg(g.height())
                                  .arg(g.x())
                                  .arg(g.y())
                                  .arg(a.width())
                                  .arg(a.height())
                                  .arg(a.x())
                                  .arg(a.y())
                                  .arg(scr->devicePixelRatio(), 0, 'f', 3)
                                  .arg(scr->logicalDotsPerInch(), 0, 'f', 1)
                                  .arg(factor, 0, 'f', 4)
                                  .arg(shell::androidLogicalPx(shell::kAndroidStripDp))
                                  .arg(g_fit.path)
                                  .arg(g_fit.usablePxW)
                                  .arg(g_fit.usablePxH)
                                  .arg(g_fit.fullPxW)
                                  .arg(g_fit.fullPxH)
                                  .arg(g_fit.insetL)
                                  .arg(g_fit.insetT)
                                  .arg(g_fit.insetR)
                                  .arg(g_fit.insetB)
                                  .arg(g_fit.contentW)
                                  .arg(g_fit.contentH)
                                  .arg(g_fit.logicalW, 0, 'f', 1)
                                  .arg(g_fit.logicalH, 0, 'f', 1)
                                  .arg(expectedW, 0, 'f', 1)
                                  .arg(expectedH, 0, 'f', 1)
                                  .arg(expectedFullW, 0, 'f', 1)
                                  .arg(expectedFullH, 0, 'f', 1)
                                  .arg(honored ? 1 : 0));
    } else {
        androidDiagCheckpoint(QStringLiteral("[android] scale active: screen=%1x%2@%3,%4 avail=%5x%6@%7,%8 dpr=%9 "
                                             "logicalDpi=%10 factor=%11 stripLogical=%12")
                                  .arg(g.width())
                                  .arg(g.height())
                                  .arg(g.x())
                                  .arg(g.y())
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

void androidFillWindow(QWidget* window, const char* why) {
    if (!window || !window->isWindow()) return;
    QScreen* scr = window->screen() ? window->screen() : QGuiApplication::primaryScreen();
    if (!scr) return;
    QRect avail = scr->availableGeometry();
    if (avail.width() <= 0 || avail.height() <= 0) return;

    QSize targetSize = avail.size();
    // Clamp to the usable logical size computed from Android window metrics/insets. If Qt's availableGeometry already
    // excludes the bars this is a no-op (within rounding); if it still spans system bars, the clamp keeps the bottom
    // movement strip above the gesture/navigation bar.
    if (g_fit.measured && g_fit.fit > 0.0) {
        const int expW = int(std::lround(g_fit.logicalW / g_fit.fit));
        const int expH = int(std::lround(g_fit.logicalH / g_fit.fit));
        if (expW > 0 && expH > 0) {
            targetSize.setWidth(std::min(targetSize.width(), expW));
            targetSize.setHeight(std::min(targetSize.height(), expH));
        }
    }
    const QRect target(avail.topLeft(), targetSize);
    const QRect before = window->geometry();
    if (window->isMaximized() || window->isFullScreen()) {
        window->setWindowState(window->windowState() & ~(Qt::WindowMaximized | Qt::WindowFullScreen));
    }
    if (window->geometry() != target) window->setGeometry(target);
    // If a widget-level setGeometry was ignored while the window exists, push the target to the native QWindow too.
    if (window->geometry() != target && window->windowHandle()) window->windowHandle()->setGeometry(target);
    const QRect after = window->geometry();

    static QString lastLog;
    const QString now =
        QStringLiteral("[android] window fill (%1): screen=%2x%3@%4,%5 avail=%6x%7@%8,%9 dpr=%10 factor=%11 "
                       "target=%12x%13@%14,%15 before=%16x%17@%18,%19 after=%20x%21@%22,%23 state=%24")
            .arg(QString::fromLatin1(why))
            .arg(scr->geometry().width())
            .arg(scr->geometry().height())
            .arg(scr->geometry().x())
            .arg(scr->geometry().y())
            .arg(avail.width())
            .arg(avail.height())
            .arg(avail.x())
            .arg(avail.y())
            .arg(scr->devicePixelRatio(), 0, 'f', 3)
            .arg(shell::androidScaleFactor(), 0, 'f', 4)
            .arg(target.width())
            .arg(target.height())
            .arg(target.x())
            .arg(target.y())
            .arg(before.width())
            .arg(before.height())
            .arg(before.x())
            .arg(before.y())
            .arg(after.width())
            .arg(after.height())
            .arg(after.x())
            .arg(after.y())
            .arg(int(window->windowState()));
    if (now != lastLog) {
        lastLog = now;
        androidDiagCheckpoint(now);
    }
}

void androidKeepWindowFilled(QWidget* window) {
    if (!window) return;
    androidFillWindow(window, "startup");
    QPointer<QWidget> guard(window);
    QScreen* scr = QGuiApplication::primaryScreen();
    if (scr) {
        QObject::connect(scr, &QScreen::availableGeometryChanged, window,
                         [guard](const QRect&) {
                             if (guard) androidFillWindow(guard, "availableGeometryChanged");
                         });
        QObject::connect(scr, &QScreen::geometryChanged, window, [guard](const QRect&) {
            if (guard) androidFillWindow(guard, "geometryChanged");
        });
    }
    QTimer::singleShot(0, window, [guard] {
        if (guard) androidFillWindow(guard, "startupQueued");
    });
    QTimer::singleShot(150, window, [guard] {
        if (guard) androidFillWindow(guard, "startupSettled");
    });
}

}  // namespace fugue::app
#endif
