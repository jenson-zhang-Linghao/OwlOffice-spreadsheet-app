#include "ui/ribbon/RibbonMenus.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QPointer>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QToolButton>

using namespace Qt::StringLiterals;

namespace hump::ribbon {
namespace {

class PopupStyle final : public QProxyStyle
{
public:
    PopupStyle() : QProxyStyle(QStyleFactory::create(u"Fusion"_s)) {}

    int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override
    {
        if (metric == PM_SmallIconSize && widget && widget->property("ribbonWideIcons").toBool())
            return 24;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *result) const override
    {
        if (hint == SH_Menu_Scrollable)
            return 1;
        if (hint == SH_ComboBox_Popup)
            return 0;
        return QProxyStyle::styleHint(hint, option, widget, result);
    }
};

class RibbonMenu final : public QMenu
{
public:
    explicit RibbonMenu(QToolButton &button) : QMenu(&button)
    {
        setStyle(popupStyle());
        button.installEventFilter(this);
        connect(this, &QMenu::aboutToShow, &button, [&button] { setOpen(button, true); });
        connect(this, &QMenu::aboutToHide, &button, [&button] { setOpen(button, false); });
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        auto *button = qobject_cast<QToolButton *>(object);
        if (button && button == parentWidget() && button->isEnabled() && !isVisible()
            && event->type() == QEvent::KeyPress) {
            const auto *key = static_cast<QKeyEvent *>(event);
            const bool popupKey = key->key() == Qt::Key_Down
                && (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::AltModifier);
            const bool accept = button->popupMode() == QToolButton::InstantPopup
                && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
                && key->modifiers() == Qt::NoModifier;
            if (popupKey || accept) {
                popup(button->mapToGlobal(QPoint(0, button->height())));
                for (auto *action : actions()) {
                    if (action->isVisible() && action->isEnabled() && !action->isSeparator()) {
                        setActiveAction(action);
                        break;
                    }
                }
                return true;
            }
        }
        return QMenu::eventFilter(object, event);
    }

private:
    static void setOpen(QToolButton &button, bool open)
    {
        button.setProperty("ribbonPopupOpen", open);
        button.style()->unpolish(&button);
        button.style()->polish(&button);
        button.update();
    }
};

}

QStyle *popupStyle()
{
    // Embedded submenu widgets may still use this style as their menus are destroyed.
    static QPointer<PopupStyle> style;
    if (!style) {
        style = new PopupStyle;
        style->setParent(qApp);
    }
    return style;
}

QMenu *menu(QToolButton *button, bool split)
{
    auto *result = new RibbonMenu(*button);
    result->setStyleSheet(uR"(
        QMenu { background: #ffffff; border: 1px solid #c9d3de; padding: 4px 0; font-size: 15px; }
        QMenu::item { padding: 5px 26px 5px 12px; color: #243247; }
        QMenu::item:selected { background: #e7f1fb; color: #243247; }
        QMenu::item:checked { color: #1d4f89; font-weight: 600; }
        QMenu::item:disabled { color: #9aa4b1; }
        QMenu::separator { height: 1px; background: #dfe5ed; margin: 3px 7px; }
        QMenu::indicator { width: 15px; height: 15px; }
    )"_s);
    button->setProperty("ribbonDropdown", true);
    button->setProperty("ribbonSplit", split);
    button->setMenu(result);
    button->setPopupMode(split ? QToolButton::MenuButtonPopup : QToolButton::InstantPopup);
    button->setFocusPolicy(Qt::TabFocus);
    if (button->toolButtonStyle() == Qt::ToolButtonIconOnly)
        button->setMinimumWidth(36);
    else
        button->setMinimumWidth(button->minimumWidth() + (split ? 10 : 7));
    return result;
}

}
