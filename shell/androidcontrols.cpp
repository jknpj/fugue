#include "shell/androidcontrols.h"

#ifdef Q_OS_ANDROID
#include <QEvent>
#include <QFont>
#include <QGridLayout>
#include <QHideEvent>
#include <QToolButton>
#include <algorithm>
#include <utility>
#include "app/androiddiag.h"

namespace fugue::shell {
namespace {
constexpr int kButton = 48;  // dp == logical pixels on Android; at or above the 44 dp touch target minimum
constexpr int kGap = 4;
constexpr int kMargin = 12;
constexpr int kPadSize = 3 * kButton + 2 * kGap;
}  // namespace

MovementPad::MovementPad(QWidget* parent, FocusFilter* filter) : QWidget(parent), filter_(filter) {
    setObjectName("movementPad");
    setAttribute(Qt::WA_NoSystemBackground);
    setAutoFillBackground(false);
    setFocusPolicy(Qt::NoFocus);
    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(kGap);
    QToolButton* up = makeButton(Qt::Key_Up, "NORTH", "dpadUp", 0x25B2);      // up-pointing triangle
    QToolButton* left = makeButton(Qt::Key_Left, "WEST", "dpadLeft", 0x25C0); // left-pointing triangle
    QToolButton* right = makeButton(Qt::Key_Right, "EAST", "dpadRight", 0x25B6);
    QToolButton* down = makeButton(Qt::Key_Down, "SOUTH", "dpadDown", 0x25BC);
    grid->addWidget(up, 0, 1);
    grid->addWidget(left, 1, 0);
    grid->addWidget(right, 1, 2);
    grid->addWidget(down, 2, 1);
    setFixedSize(kPadSize, kPadSize);
    if (parent) parent->installEventFilter(this);
    place();
}

MovementPad::~MovementPad() { releaseAll(); }

QToolButton* MovementPad::makeButton(int qtKey, const char* name, const char* objectName, ushort glyph) {
    auto* b = new QToolButton(this);
    b->setObjectName(QString::fromLatin1(objectName));
    b->setText(QString(QChar(glyph)));
    b->setToolTip(QStringLiteral("Move %1").arg(QString::fromLatin1(name).toLower()));
    b->setAccessibleName(QStringLiteral("Move %1").arg(QString::fromLatin1(name).toLower()));
    b->setFocusPolicy(Qt::NoFocus);
    b->setAutoRepeat(false);
    b->setFixedSize(kButton, kButton);
    QFont font = b->font();
    font.setPixelSize(22);
    font.setBold(true);
    b->setFont(font);
    b->setStyleSheet(QStringLiteral(
        "QToolButton { color: #f2f6fa; background-color: rgba(15, 20, 28, 150);"
        " border: 1px solid rgba(255, 255, 255, 95); border-radius: 10px; }"
        "QToolButton:pressed { background-color: rgba(70, 120, 180, 220); }"));
    connect(b, &QToolButton::pressed, this, [this, qtKey, name] { pressKey(qtKey, name); });
    connect(b, &QToolButton::released, this, [this, qtKey, name] { releaseKey(qtKey, name); });
    return b;
}

bool MovementPad::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget()) {
        if (event->type() == QEvent::Resize) {
            place();
        } else if (event->type() == QEvent::Show) {
            place();
            raise();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void MovementPad::hideEvent(QHideEvent* event) {
    releaseAll();
    QWidget::hideEvent(event);
}

void MovementPad::place() {
    QWidget* p = parentWidget();
    if (!p) return;
    const int x = kMargin;
    const int y = std::max(kMargin, p->height() - kPadSize - kMargin);
    move(x, y);
    raise();
}

void MovementPad::pressKey(int qtKey, const char* name) {
    if (held_.contains(qtKey)) return;
    held_.insert(qtKey);
    fugue::app::androidDiagCheckpoint(QStringLiteral("[android] dpad press %1").arg(QString::fromLatin1(name)));
    if (filter_) filter_->virtualKeyPress(qtKey, Qt::NoModifier);
}

void MovementPad::releaseKey(int qtKey, const char* name) {
    if (!held_.remove(qtKey)) return;
    fugue::app::androidDiagCheckpoint(QStringLiteral("[android] dpad release %1").arg(QString::fromLatin1(name)));
    if (filter_) filter_->virtualKeyRelease(qtKey, Qt::NoModifier);
}

void MovementPad::releaseAll() {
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
