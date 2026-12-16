#include "app/androidback.h"
#ifdef Q_OS_ANDROID
#include <QApplication>
#include <QMessageBox>
#include <QMetaObject>
#include <QPointer>
#include <QPushButton>
#include <atomic>
#include "app/androiddiag.h"
#include "app/backdecision.h"
#include "shell/androidpopups.h"

namespace fugue::app {
namespace {
std::atomic<bool> g_gameActive{false};  // read on the Android UI thread, written on the GUI thread
std::atomic<bool> g_confirmOpen{false};
QPointer<QWidget> g_gameWindow;         // GUI thread only
QPointer<QMessageBox> g_confirm;        // GUI thread only

void log(const QString& s) { androidDiagCheckpoint(QStringLiteral("[android] back: ") + s); }

// GUI thread. A Qt::Dialog window: Qt's Android window code shows the system bars again for a regular top-level window
// (QAndroidPlatformWindow::updateSystemUiVisibility -> showNormal) but skips Popup/Dialog/Sheet windows, so the immersive
// fullscreen stays. (The Logs viewer is the same kind of window.)
void showConfirm() {
    if (g_confirm) return;
    auto* box = new QMessageBox(QMessageBox::Question, QStringLiteral("Fugue"), QStringLiteral("Disconnect and quit?"),
                                QMessageBox::NoButton, g_gameWindow.data());
    box->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton* quit = box->addButton(QStringLiteral("Quit"), QMessageBox::AcceptRole);
    QPushButton* cancel = box->addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    box->setStyleSheet(QStringLiteral("QPushButton { min-height: 48px; min-width: 110px; }"));
    g_confirm = box;
    g_confirmOpen = true;
    QObject::connect(box, &QDialog::finished, qApp, [box, quit](int) {
        g_confirmOpen = false;
        if (box->clickedButton() == quit) {
            log(QStringLiteral("quit confirmed - disconnecting"));
            QCoreApplication::quit();
        } else {
            log(QStringLiteral("quit cancelled - back to the game"));
        }
    });
    box->open();  // not exec(): the game keeps running behind it
}
}  // namespace

void androidBackSetGameWindow(QWidget* window) {
    g_gameWindow = window;
    g_gameActive = window != nullptr;
    if (window)
        QObject::connect(window, &QObject::destroyed, qApp, [] { g_gameActive = false; });
}

bool androidBackHandle() {
    const bool popup = shell::androidHasOpenPopup();
    const bool confirm = g_confirmOpen.load();
    const bool game = g_gameActive.load();
    const BackDecision d = decideBack(popup, confirm, game);
    log(QStringLiteral("%1 (popup=%2 confirm=%3 game=%4)")
            .arg(QString::fromLatin1(backDecisionName(d)))
            .arg(popup)
            .arg(confirm)
            .arg(game));
    switch (d) {
        case BackDecision::Pass: return false;
        case BackDecision::ClosePopup:
            QMetaObject::invokeMethod(qApp, [] { shell::androidCloseTopPopupByPlayer("back"); }, Qt::QueuedConnection);
            return true;
        case BackDecision::CancelConfirm:
            QMetaObject::invokeMethod(qApp, [] { if (g_confirm) g_confirm->reject(); }, Qt::QueuedConnection);
            return true;
        case BackDecision::ConfirmQuit:
            QMetaObject::invokeMethod(qApp, [] { showConfirm(); }, Qt::QueuedConnection);
            return true;
    }
    return false;
}

}  // namespace fugue::app
#endif