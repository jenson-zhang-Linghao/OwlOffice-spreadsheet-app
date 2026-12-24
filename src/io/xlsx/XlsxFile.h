#pragma once

#include "io/WorkbookReadProgress.h"

#include "formula/FormulaEngine.h"
#include "io/zip/ZipPackage.h"

namespace hump {

struct XlsxSource
{
    ZipPackage parts;
    QString workbookPart;
    QString sharedStringsPart;
    QStringList worksheetParts;
    Workbook baseline;
};

enum class XlsxValueSave { Saved, RequiresRewrite, Failed };

bool readXlsx(const QString &path, Workbook &book, QString &error, WorkbookReadProgress *progress = nullptr,
              XlsxSource *source = nullptr, FormulaResults *evaluated = nullptr);
bool matchesXlsxSource(const QString &path, const XlsxSource &source, QString &error);
XlsxValueSave saveXlsxValues(const QString &path, const Workbook &book, XlsxSource &source, QString &error);
bool writeXlsx(const QString &path, const Workbook &book, const FormulaResults &results, QString &error, XlsxSource *source = nullptr);

namespace xlsx {

bool decodePackage(ZipPackage parts, const QString &location, Workbook &book, QString &error,
                   WorkbookReadProgress *progress, XlsxSource *source, FormulaResults *evaluated);
bool encodePackage(const QString &location, const Workbook &book, const FormulaResults &results,
                   ZipPackage &parts, QString &error);

}

}
