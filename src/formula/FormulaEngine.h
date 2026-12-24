#pragma once

#include "model/Workbook.h"
#include <stop_token>

namespace hump {

using SheetResults = QHash<CellKey, Value>;
using FormulaResults = QList<SheetResults>;

struct WorkbookReadProgress;
FormulaResults calculate(const Workbook &book, std::stop_token stop = {}, WorkbookReadProgress *progress = nullptr);
FormulaResults calculateReliable(const Workbook &book);
QList<QSet<CellKey>> cachedFormulaCells(const Workbook &book);
Value calculateExpression(const Workbook &book, int sheet, const QString &formula, const FormulaResults *cached = nullptr);
bool canParseFormula(QStringView formula);
FormulaResults calculateSheet(const Workbook &book, int sheet, const FormulaResults &previous);
QString suggestedFormulaNumberFormat(const QString &formula);
Value calculatedValue(const Cell &cell, const FormulaResults &results, int sheet, Address address);

}
