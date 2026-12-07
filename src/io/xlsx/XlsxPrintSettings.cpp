#include "io/xlsx/XlsxPrintSettings.h"
#include "io/xlsx/XlsxStyles.h"

#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

using namespace Qt::StringLiterals;

namespace hump::xlsx {

bool readPageAttributes(QXmlStreamReader &xml, QMap<QString, QString> &attributes, QString *printerId)
{
    bool supported = true;
    const auto source = xml.attributes();
    for (const auto &attribute : source) {
        if (attribute.namespaceUri().isEmpty())
            attributes.insert(attribute.name().toString(), attribute.value().toString());
        else if (printerId && attribute.name() == u"id" && attribute.namespaceUri().endsWith(u"/relationships"))
            *printerId = attribute.value().toString();
        else
            supported = false;
    }
    while (xml.readNextStartElement()) {
        xml.skipCurrentElement();
        supported = false;
    }
    return supported;
}

bool readPrintRanges(const QString &formula, QStringView sheet, bool titles, SheetPrintSettings &settings)
{
    static const QRegularExpression item(u"\\s*(?:('(?:[^']|'')+'|[^'!,]+)!)?([^!,']+)(?:,|$)"_s);
    static const QRegularExpression rows(u"^\\$?([1-9][0-9]{0,6}):\\$?([1-9][0-9]{0,6})$"_s);
    static const QRegularExpression columns(u"^\\$?([A-Z]{1,3}):\\$?([A-Z]{1,3})$"_s,
        QRegularExpression::CaseInsensitiveOption);
    if (titles ? !settings.titles.isEmpty() : !settings.areas.isEmpty())
        return false;
    QList<Range> printAreas;
    QList<SheetPrintTitle> printTitles;
    qsizetype offset = 0;
    while (offset < formula.size()) {
        const auto match = item.match(formula, offset, QRegularExpression::NormalMatch,
                                      QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch())
            return false;
        auto qualifier = match.captured(1).trimmed();
        if (qualifier.startsWith(u'\''))
            qualifier = qualifier.sliced(1, qualifier.size() - 2).replace(u"''"_s, u"'"_s);
        if (!qualifier.isEmpty() && qualifier.compare(sheet, Qt::CaseInsensitive) != 0)
            return false;
        const auto address = match.capturedView(2).trimmed();
        Range range;
        bool repeatRows = false;
        if (!titles) {
            range = Range::parse(address);
        } else if (const auto match = rows.matchView(address); match.hasMatch()) {
            range = {{match.capturedView(1).toInt() - 1, 0}, {match.capturedView(2).toInt() - 1, MaxColumns - 1}};
            repeatRows = true;
        } else if (const auto match = columns.matchView(address); match.hasMatch()) {
            range = {{0, Address::parse(match.captured(1) + u'1').column},
                     {MaxRows - 1, Address::parse(match.captured(2) + u'1').column}};
        }
        if (!range.isValid())
            return false;
        if (titles)
            printTitles.append({range, repeatRows});
        else
            printAreas.append(range);
        offset = match.capturedEnd();
    }
    if ((printAreas.isEmpty() && printTitles.isEmpty()) || formula.endsWith(u','))
        return false;
    if (titles)
        settings.titles = std::move(printTitles);
    else
        settings.areas = std::move(printAreas);
    return true;
}

QString writePrintRanges(const Sheet &sheet, bool titles)
{
    const auto prefix = u'\'' + QString(sheet.name).replace(u"'"_s, u"''"_s) + u"'!"_s;
    const auto absolute = [](Address at) { return u'$' + columnName(at.column) + u'$' + QString::number(at.row + 1); };
    QStringList text;
    if (!titles) {
        for (const auto &range : sheet.print.areas) {
            auto ref = absolute(range.first);
            if (range.first != range.last)
                ref += u':' + absolute(range.last);
            text.append(prefix + ref);
        }
    } else {
        for (const auto &title : sheet.print.titles) {
            const auto &range = title.range;
            const auto first = title.rows ? QString::number(range.first.row + 1) : columnName(range.first.column);
            const auto last = title.rows ? QString::number(range.last.row + 1) : columnName(range.last.column);
            text.append(prefix + u'$' + first + u":$"_s + last);
        }
    }
    return text.join(u',');
}

void writePageAttributeElement(QXmlStreamWriter &xml, const QString &name, const QMap<QString, QString> &attributes, bool printer)
{
    if (attributes.isEmpty() && !printer)
        return;
    xml.writeEmptyElement(name);
    for (auto it = attributes.cbegin(); it != attributes.cend(); ++it)
        xml.writeAttribute(it.key(), it.value());
    if (printer)
        xml.writeAttribute(OfficeRelsNs, u"id"_s, PrinterRelationshipId);
}

}
