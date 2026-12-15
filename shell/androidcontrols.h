// Android-only on-screen controls: the translucent movement D-pad over the map. Desktop builds compile nothing here.
#pragma once

#include <QtGlobal>

#ifdef Q_OS_ANDROID
#include <QPointer>
#include <QSet>
#include <QWidget>
#include "shell/focusfilter.h"

class QToolButton;

namespace fugue::shell {

// Compact translucent four-direction pad, child of the default MapWidget and kept in its bottom-left corner. Each button
// is a 48 dp touch target; pressed/released hold and release the matching virtual arrow through FocusFilter, which routes
// the skin's movement macros even while the chat field has focus. Buttons take no focus, so typing and the IME stay put.
class MovementPad : public QWidget {
public:
    explicit MovementPad(QWidget* parent, FocusFilter* filter);
    ~MovementPad() override;

    void setFilter(FocusFilter* filter) { filter_ = filter; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QToolButton* makeButton(int qtKey, const char* name, const char* objectName, ushort glyph);
    void place();
    void pressKey(int qtKey, const char* name);
    void releaseKey(int qtKey, const char* name);
    void releaseAll();

    QPointer<FocusFilter> filter_;
    QSet<int> held_;
};

}  // namespace fugue::shell
#endif
