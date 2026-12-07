#pragma once

#include "formula/FormulaEngine.h"

namespace hump {

bool readXlsx(const QString &path, Workbook &book, QString &error);
bool writeXlsx(const QString &path, const Workbook &book, const FormulaResults &results, QString &error);

}
