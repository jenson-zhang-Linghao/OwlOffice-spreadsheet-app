#pragma once

class QMenu;
class QStyle;
class QToolButton;

namespace hump::ribbon {

QStyle *popupStyle();
QMenu *menu(QToolButton *button, bool split = false);

}
