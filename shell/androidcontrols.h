// Android-only on-screen controls: a reserved bottom movement strip outside the skin/map. Desktop builds compile
// nothing here.
#pragma once
#include <QtGlobal>

#ifdef Q_OS_ANDROID
#include <QPointer>
#include <QSet>
#include <QWidget>
#include "shell/focusfilter.h"
#endif

class QToolButton;

namespace fugue::shell {

// Height in Android dp of the bottom control strip reserved below the skin's client area. Kept constant in physical
// dp (touch size), independent of the fit-to-screen Qt scale factor.
constexpr int kAndroidStripDp = 56;

#ifdef Q_OS_ANDROID
// Effective global Qt scale factor (our QT_SCALE_FACTOR fit factor, or an explicit user value). 1.0 when unset.
double androidScaleFactor();
// Converts a design dp length to logical pixels under the effective scale factor so touch targets stay 48 dp.
int androidLogicalPx(int dp);

// Horizontal movement bar (left, up, down, right), a persistent child of SkinWindow laid out in reserved space at the
// bottom edge of the window, below the skin's client area and status strip, so it never covers the map or HUD controls.
// Each arrow is a 48 dp touch target wired to FocusFilter::virtualKeyPress/Release (Map zone, REP holds). Buttons take
// no focus; held keys are released on hide or application deactivation.
class MovementStrip : public QWidget {
public:
    explicit MovementStrip(QWidget* parent, FocusFilter* filter);
    ~MovementStrip() override;

    void setFilter(FocusFilter* filter) { filter_ = filter; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QToolButton* makeButton(int qtKey, const char* name, const char* objectName, ushort glyph);
    void pressKey(int qtKey, const char* name);
    void releaseKey(int qtKey, const char* name);
    void releaseAll();

    QPointer<FocusFilter> filter_;
    QSet<int> held_;
};
#endif

}  // namespace fugue::shell
