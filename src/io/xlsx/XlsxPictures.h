#pragma once

#include "model/Sheet.h"

#include <functional>

namespace hump::xlsx {

bool readDrawings(const QByteArray &drawing, const std::function<QByteArray(QString)> &media,
                  const std::function<QByteArray(QString)> &charts, Sheet &sheet, qint64 &remainingPixels);
QByteArray writeDrawings(const Sheet &sheet);

}
