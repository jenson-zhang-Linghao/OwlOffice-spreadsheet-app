#pragma once

#include "io/WorkbookReadProgress.h"

#include "formula/FormulaEngine.h"

#include <QStringConverter>

namespace hump {

using TextRows = QList<QStringList>;
inline constexpr qsizetype MaxDelimitedCells = 2'000'000;
bool parseDelimited(QStringView text, QChar delimiter, TextRows &rows, QString &error,
                    qsizetype cellLimit = MaxDelimitedCells, std::stop_token stop = {}, bool strictQuotes = false,
                    WorkbookReadProgress *progress = nullptr);
QString writeDelimited(const TextRows &rows, QChar delimiter);
struct CsvSource
{
    QByteArray bytes;
    TextRows rows;
    QMap<CellKey, Cell> cells;
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    QChar delimiter = u',';
    QString newline = QStringLiteral("\r\n");
    QString separatorDirective;
    QString sheetName;
    bool bom = false;
    bool gb18030 = false;
    bool finalNewline = true;
};

bool readCsv(const QString &path, Workbook &book, QString &error, WorkbookReadProgress *progress = nullptr,
             CsvSource *source = nullptr);
bool writeCsv(const QString &path, const Workbook &book, const FormulaResults &results, const CsvSource &format,
              bool overwriteOriginal, CsvSource &saved, QString &error);

}
