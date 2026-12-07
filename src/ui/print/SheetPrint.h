#pragma once

#include "formula/FormulaEngine.h"

class QWidget;

namespace hump {

bool previewSheetPrint(const Workbook &book, const FormulaResults &results, Range selection, QWidget *parent);

}
