#pragma once

#include "model/ChartData.h"
#include <QRectF>

class QPainter;

namespace hump {

void paintChart(QPainter &painter, const QRectF &bounds, const SheetChart &chart, const ChartData &data, bool selected = false);

}
