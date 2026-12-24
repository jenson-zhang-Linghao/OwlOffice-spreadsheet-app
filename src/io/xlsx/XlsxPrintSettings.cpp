#include "io/xlsx/XlsxPrintSettings.h"
#include "io/xlsx/XlsxStyles.h"

#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>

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
        if (const auto match = rows.matchView(address); match.hasMatch()) {
            range = {{match.capturedView(1).toInt() - 1, 0}, {match.capturedView(2).toInt() - 1, MaxColumns - 1}};
            repeatRows = true;
        } else if (const auto match = columns.matchView(address); match.hasMatch()) {
            range = {{0, Address::parse(match.captured(1) + u'1').column},
                     {MaxRows - 1, Address::parse(match.captured(2) + u'1').column}};
        } else if (!titles) {
            range = Range::parse(address);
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
    // Some exporters include the same titles twice with the row and column terms exchanged.
    if (titles) {
        if (!settings.titles.isEmpty())
            return std::is_permutation(settings.titles.cbegin(), settings.titles.cend(), printTitles.cbegin(), printTitles.cend());
        settings.titles = std::move(printTitles);
    } else {
        if (!settings.areas.isEmpty())
            return settings.areas == printAreas;
        settings.areas = std::move(printAreas);
    }
    return true;
}

bool readPrintBreaks(QXmlStreamReader &xml, QList<SheetPrintBreak> &breaks, bool rows)
{
    const int limit = rows ? MaxRows : MaxColumns;
    const int crossLimit = rows ? MaxColumns : MaxRows;
    bool supported = true;
    while (xml.readNextStartElement()) {
        const auto attrs = xml.attributes();
        bool valid = false, validFirst = false, validLast = false;
        const int index = attrs.value(u"id").toInt(&valid);
        const int first = attrs.hasAttribute(u"min") ? attrs.value(u"min").toInt(&validFirst) : 0;
        const int last = attrs.hasAttribute(u"max") ? attrs.value(u"max").toInt(&validLast) : 0;
        const auto flag = [&](QStringView key) {
            return attrs.value(key) == u"1" || attrs.value(key) == u"true";
        };
        if (xml.name() != u"brk" || !valid || index <= 0 || index >= limit
            || (attrs.hasAttribute(u"min") && !validFirst) || (attrs.hasAttribute(u"max") && !validLast)
            || first < 0 || first > last || last >= crossLimit || breaks.size() >= 1026) {
            supported = false;
        } else {
            breaks.append({index, first, last, flag(u"man"), flag(u"pt")});
        }
        xml.skipCurrentElement();
    }
    return supported;
}

void writePrintBreaks(QXmlStreamWriter &xml, const QList<SheetPrintBreak> &breaks, bool rows)
{
    if (breaks.isEmpty())
        return;
    xml.writeStartElement(rows ? u"rowBreaks"_s : u"colBreaks"_s);
    xml.writeAttribute(u"count"_s, QString::number(breaks.size()));
    xml.writeAttribute(u"manualBreakCount"_s, QString::number(std::ranges::count(breaks, true, &SheetPrintBreak::manual)));
    for (const auto &entry : breaks) {
        xml.writeEmptyElement(u"brk"_s);
        xml.writeAttribute(u"id"_s, QString::number(entry.index));
        xml.writeAttribute(u"min"_s, QString::number(entry.first));
        xml.writeAttribute(u"max"_s, QString::number(entry.last));
        if (entry.manual)
            xml.writeAttribute(u"man"_s, u"1");
        if (entry.pivot)
            xml.writeAttribute(u"pt"_s, u"1");
    }
    xml.writeEndElement();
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
