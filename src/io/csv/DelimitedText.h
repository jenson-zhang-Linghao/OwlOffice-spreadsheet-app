#pragma once

#include "model/Workbook.h"

namespace hump {

using TextRows = QList<QStringList>;
bool parseDelimited(QStringView text, QChar delimiter, TextRows &rows, QString &error,
                    qsizetype cellLimit = 2'000'000);
QString writeDelimited(const TextRows &rows, QChar delimiter);
bool readCsv(const QString &path, Workbook &book, QString &error);

}
