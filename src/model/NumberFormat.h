#pragma once

#include "model/Cell.h"

#include <QDate>
#include <optional>

namespace hump {

enum class NumberFormatKind { General, Text, Numeric, Percent, Date, Time, DateTime };

QString builtinNumberFormat(int id);
int builtinNumberFormatId(const QString &format);
NumberFormatKind numberFormatKind(QStringView code);
std::optional<double> excelDateSerial(QDate date, bool date1904);
QDate dateFromExcelSerial(double serial, bool date1904);
QString displayValue(const Value &value, const CellStyle &style, bool date1904);

}
