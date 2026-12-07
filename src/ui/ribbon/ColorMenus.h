#pragma once

#include <QColor>
#include <QIcon>
#include <functional>

class QMenu;
class QToolButton;

namespace hump::ribbon {

QIcon swatch(QColor color);
void populateColors(QMenu &menu, const QString &reset, std::function<QColor()> current,
                    std::function<void(QColor)> apply);
void configureColorButton(QToolButton &button, QStringView artwork, QColor initial, const QString &reset,
                          std::function<QColor()> current, std::function<void(QColor)> apply);

}
