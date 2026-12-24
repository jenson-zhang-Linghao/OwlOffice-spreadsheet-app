#pragma once

#include "formula/FormulaEngine.h"

namespace hump {

const DataValidation *validationAt(const Sheet &sheet, Address address);
QList<DataValidation> validationsOutside(const QList<DataValidation> &rules, Range removed);
std::optional<QStringList> validationOptions(const Workbook &book, const FormulaResults &results, int sheet,
                                             const DataValidation &rule, Address address);
bool validCellValue(const Workbook &book, const FormulaResults &results, int sheet, const DataValidation &rule,
                    Address address, const Value &value);

}
