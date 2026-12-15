#include "shell/androidcontrols.h"

#ifdef Q_OS_ANDROID
#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QPalette>
#include <QToolButton>
#include <algorithm>
#include <cmath>
#include <utility>
#include "app/androiddiag.h"

namespace fugue::shell {
namespace {
constexpr int kButtonDp = 48;  // at or above the 44 dp touch target minimum, in physical dp
constexpr int kGapDp = 6;
constexpr int kSideMarginDp = 10;
}  // namespace

double androidScaleFactor() {
    bool ok = false;
    const double value = qEnvironmentVariable("QT_SCALE_FACTOR").toDouble(&ok);
    return ok && value > 0.05 ? value : 1.0;
}

int androidLogicalPx(int dp) { return std::max(1, int(std::lround(double(dp) / androidScaleFactor()))); }

MovementStrip::MovementStrip(QWidget* parent, FocusFilter* filter) : QWidget(parent), filter_(filter) {
    setObjectName("movementStrip");
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(15, 20, 28));
    setPalette(pal);
    setFocusPolicy(Qt::NoFocus);
    setStyleSheet(QStringLiteral("QWidget#movementStrip { background-color: #0f141c; border-top: 1px solid #3a4350; }"));

    const int button = androidLogicalPx(kButtonDp);
    const int gap = androidLogicalPx(kGapDp);
    const int side = androidLogicalPx(kSideMarginDp);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(side, 0, side, 0);
    row->setSpacing(gap);
    QToolButton* left = makeButton(Qt::Key_Left, "WEST", "dpadLeft", 0x25C0);
    QToolButton* up = makeButton(Qt::Key_Up, "NORTH", "dpadUp", 0x25B2);
    QToolButton* down = makeButton(Qt::Key_Down, "SOUTH", "dpadDown", 0x25BC);
    QToolButton* right = makeButton(Qt::Key_Right, "EAST", "dpadRight", 0x25B6);
    for (QToolButton* b : {left, up, down, right}) {
        b->setFixedSize(button, button);
        row->addWidget(b);
    }
    row->addStretch(1);  // compact cluster at the left (left thumb); the rest of the strip stays empty spare space
    setFixedHeight(androidLogicalPx(kAndroidStripDp));
    if (qApp) qApp->installEventFilter(this);
}

MovementStrip::~MovementStrip() { releaseAll(); }

QToolButton* MovementStrip::makeButton(int qtKey, const char* name, const char* objectName, ushort glyph) {
    auto* b = new QToolButton(this);
    b->setObjectName(QString::fromLatin1(objectName));
    b->setText(QString(QChar(glyph)));
    b->setToolTip(QStringLiteral("Move %1").arg(QString::fromLatin1(name).toLower()));
    b->setAccessibleName(QStringLiteral("Move %1").arg(QString::fromLatin1(name).toLower()));
    b->setFocusPolicy(Qt::NoFocus);
    b->setAutoRepeat(false);
    QFont font = b->font();
    font.setPixelSize(androidLogicalPx(22));
    font.setBold(true);
    b->setFont(font);
    const int radius = androidLogicalPx(10);
    const int border = std::max(1, androidLogicalPx(1));
    b->setStyleSheet(QStringLiteral("QToolButton { color: #f2f6fa; background-color: #232a36;"
                                    " border: %1px solid rgba(255, 255, 255, 110); border-radius: %2px; }"
                                    "QToolButton:pressed { background-color: #4678b4; }")
                         .arg(border)
                         .arg(radius));
    connect(b, &QToolButton::pressed, this, [this, qtKey, name] { pressKey(qtKey, name); });
    connect(b, &QToolButton::released, this, [this, qtKey, name] { releaseKey(qtKey, name); });
    return b;
}

bool MovementStrip::eventFilter(QObject* watched, QEvent* event) {
    if (watched == qApp && event->type() == QEvent::ApplicationStateChange &&
        QGuiApplication::applicationState() != Qt::ApplicationActive) {
        releaseAll();
    }
    return QWidget::eventFilter(watched, event);
}

void MovementStrip::hideEvent(QHideEvent* event) {
    releaseAll();
    QWidget::hideEvent(event);
}

void MovementStrip::pressKey(int qtKey, const char* name) {
    if (held_.contains(qtKey)) return;
    held_.insert(qtKey);
    fugue::app::androidDiagCheckpoint(QStringLiteral("[android] dpad press %1").arg(QString::fromLatin1(name)));
    if (filter_) filter_->virtualKeyPress(qtKey, Qt::NoModifier);
}

void MovementStrip::releaseKey(int qtKey, const char* name) {
    if (!held_.remove(qtKey)) return;
    fugue::app::androidDiagCheckpoint(QStringLiteral("[android] dpad release %1").arg(QString::fromLatin1(name)));
    if (filter_) filter_->virtualKeyRelease(qtKey, Qt::NoModifier);
}

void MovementStrip::releaseAll() {
    const QSet<int> keys = std::exchange(held_, QSet<int>{});
    for (int key : keys) {
        const char* name = key == Qt::Key_Up      ? "NORTH"
                           : key == Qt::Key_Down  ? "SOUTH"
                           : key == Qt::Key_Left  ? "WEST"
                           : key == Qt::Key_Right ? "EAST"
                                                  : "KEY";
        fugue::app::androidDiagCheckpoint(QStringLiteral("[android] dpad release %1").arg(QString::fromLatin1(name)));
        if (filter_) filter_->virtualKeyRelease(key, Qt::NoModifier);
    }
}

}  // namespace fugue::shell
#endif
