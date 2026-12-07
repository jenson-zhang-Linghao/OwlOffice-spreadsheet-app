#pragma once

#include <Qt>
#include <functional>

class QComboBox;
class QString;

namespace ChoiceMenus {

inline constexpr int SampleRole = Qt::UserRole + 2;

QComboBox *createNumberMenu(std::function<void(QComboBox &)> refresh);

QComboBox *createFontMenu();
QComboBox *createSizeMenu();
void syncFont(QComboBox &menu, const QString &family);
void syncSize(QComboBox &menu, qreal size);

}
