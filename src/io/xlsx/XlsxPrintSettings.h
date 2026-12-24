#pragma once

#include "model/Sheet.h"

class QXmlStreamReader;
class QXmlStreamWriter;

namespace hump::xlsx {

inline constexpr auto PrinterRelationshipId = u"sheetPrinterSettings";

bool readPageAttributes(QXmlStreamReader &xml, QMap<QString, QString> &attributes, QString *printerId = nullptr);
bool readPrintRanges(const QString &formula, QStringView sheet, bool titles, SheetPrintSettings &settings);
bool readPrintBreaks(QXmlStreamReader &xml, QList<SheetPrintBreak> &breaks, bool rows);
void writePrintBreaks(QXmlStreamWriter &xml, const QList<SheetPrintBreak> &breaks, bool rows);
QString writePrintRanges(const Sheet &sheet, bool titles);
void writePageAttributeElement(QXmlStreamWriter &xml, const QString &name, const QMap<QString, QString> &attributes,
                               bool printer = false);

}
