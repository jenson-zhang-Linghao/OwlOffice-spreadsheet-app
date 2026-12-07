#pragma once

#include "model/ChartData.h"

namespace hump::xlsx {

inline constexpr auto ChartNs = u"http://schemas.openxmlformats.org/drawingml/2006/chart";

QByteArray writeChart(const Workbook &book, const FormulaResults &results, int sheet, const SheetChart &chart);
bool readChart(const QByteArray &bytes, SheetChart &chart, bool &advanced);

}
