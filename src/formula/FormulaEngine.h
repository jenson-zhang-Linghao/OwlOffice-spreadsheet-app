#pragma once

#include "model/Workbook.h"

namespace hump {

using SheetResults = QHash<CellKey, Value>;
using FormulaResults = QList<SheetResults>;

FormulaResults calculate(const Workbook &book);
FormulaResults calculateSheet(const Workbook &book, int sheet, const FormulaResults &previous);
QString suggestedFormulaNumberFormat(const QString &formula);
Value calculatedValue(const Cell &cell, const FormulaResults &results, int sheet, Address address);

}
