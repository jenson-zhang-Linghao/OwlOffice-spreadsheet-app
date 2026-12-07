#include "io/xlsx/XlsxLinks.h"
#include "io/xlsx/XlsxStyles.h"
#include "io/xlsx/XlsxText.h"
#include "formula/References.h"

#include <QDomDocument>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump::xlsx {
namespace {

constexpr auto ExternalLinkPath = u"http://schemas.openxmlformats.org/officeDocument/2006/relationships/externalLinkPath";

QString readTarget(const QByteArray &relationships, const QString &id)
{
    QXmlStreamReader xml(relationships);
    if (id.isEmpty() || !xml.readNextStartElement() || xml.name() != u"Relationships")
        return {};
    while (xml.readNextStartElement()) {
        const auto attrs = xml.attributes();
        const auto type = attrs.value(u"Type");
        if (xml.name() == u"Relationship" && attrs.value(u"Id") == id && attrs.value(u"TargetMode") == u"External"
            && (type.endsWith(u"/externalLinkPath") || type.endsWith(u"/externalReference")))
            return attrs.value(u"Target").toString();
        xml.skipCurrentElement();
    }
    return {};
}

std::optional<Value> cacheValue(QStringView type, const QString &text, bool hasValue)
{
    if (!hasValue)
        return Value{};
    if (type == u"b")
        return Value::boolean(text == u"1" || text == u"true");
    if (type == u"e")
        return Value::error(text);
    if (type == u"str")
        return Value::string(decodeExcelText(text));
    if (type.isEmpty() || type == u"n") {
        if (text.isEmpty())
            return Value{};
        bool ok = false;
        const auto number = text.toDouble(&ok);
        if (ok && std::isfinite(number))
            return Value::numeric(number);
    }
    return {};
}

bool readSheetCache(QXmlStreamReader &xml, LinkedSheet &sheet)
{
    bool supported = true;
    while (xml.readNextStartElement()) {
        if (xml.name() != u"row") {
            xml.skipCurrentElement();
            supported = false;
            continue;
        }
        while (xml.readNextStartElement()) {
            if (xml.name() != u"cell") {
                xml.skipCurrentElement();
                supported = false;
                continue;
            }
            const auto address = Address::parse(xml.attributes().value(u"r"));
            const auto type = xml.attributes().value(u"t").toString();
            QString text;
            bool hasValue = false;
            while (xml.readNextStartElement()) {
                if (xml.name() == u"v") {
                    hasValue = true;
                    text = xml.readElementText();
                } else {
                    supported = false;
                    xml.skipCurrentElement();
                }
            }
            const auto value = cacheValue(type, text, hasValue);
            if (address.isValid() && value)
                sheet.cells.insert(address.key(), *value);
            else
                supported = false;
        }
    }
    return supported;
}

bool readExternalBook(QXmlStreamReader &xml, const QByteArray &relationships, const QString &path, WorkbookLink &link)
{
    auto id = xml.attributes().value(OfficeRelsNs, u"id").toString();
    if (id.isEmpty()) {
        for (const auto &attribute : xml.attributes()) {
            if (attribute.name() == u"id" && attribute.namespaceUri().endsWith(u"/relationships"))
                id = attribute.value().toString();
        }
    }
    link.target = loadWorkbookLinkTarget(readTarget(relationships, id), path);
    bool supported = !link.target.isEmpty();
    while (xml.readNextStartElement()) {
        if (xml.name() == u"sheetNames") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"sheetName")
                    link.sheets.append({decodeExcelText(xml.attributes().value(u"val").toString()), {}, false});
                else
                    supported = false;
                xml.skipCurrentElement();
            }
        } else if (xml.name() == u"sheetDataSet") {
            while (xml.readNextStartElement()) {
                bool ok = false;
                const int index = xml.attributes().value(u"sheetId").toInt(&ok);
                if (xml.name() == u"sheetData" && ok && index >= 0 && index < link.sheets.size()) {
                    supported = readSheetCache(xml, link.sheets[index]) && supported;
                } else {
                    supported = false;
                    xml.skipCurrentElement();
                }
            }
        } else {
            // Preserve defined names and other extensions verbatim alongside the link data we understand.
            supported = false;
            xml.skipCurrentElement();
        }
    }
    return supported;
}

QMap<CellKey, Value> referencedCells(const LinkedSheet &sheet, const QList<Range> &ranges, qint64 &emptyBudget)
{
    if (!sheet.complete)
        return sheet.cells;
    QMap<CellKey, Value> snapshot;
    for (const auto &range : ranges) {
        forEachCell(sheet.cells, range, [&](Address address, const Value &value) { snapshot.insert(address.key(), value); });
        if (range.size() > emptyBudget)
            continue;
        // An explicit empty entry lets a reopen distinguish a referred-to blank from an uncached cell.
        emptyBudget -= range.size();
        for (int row = range.first.row; row <= range.last.row; ++row) {
            for (int column = range.first.column; column <= range.last.column; ++column) {
                const auto key = Address{row, column}.key();
                if (!snapshot.contains(key))
                    snapshot.insert(key, {});
            }
        }
    }
    return snapshot;
}

void writeSheetCache(QXmlStreamWriter &xml, const QMap<CellKey, Value> &cells)
{
    int row = -1;
    for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
        const auto address = Address::fromKey(it.key());
        if (row != address.row) {
            if (row >= 0)
                xml.writeEndElement();
            row = address.row;
            xml.writeStartElement(u"row"_s);
            xml.writeAttribute(u"r"_s, QString::number(row + 1));
        }
        const auto &value = it.value();
        xml.writeStartElement(u"cell"_s);
        xml.writeAttribute(u"r"_s, address.name());
        switch (value.type) {
        case Value::Text:
            xml.writeAttribute(u"t"_s, u"str");
            xml.writeTextElement(u"v"_s, encodeExcelText(value.text));
            break;
        case Value::Boolean:
            xml.writeAttribute(u"t"_s, u"b");
            xml.writeTextElement(u"v"_s, value.number ? u"1"_s : u"0"_s);
            break;
        case Value::Error:
            xml.writeAttribute(u"t"_s, u"e");
            xml.writeTextElement(u"v"_s, value.text);
            break;
        case Value::Number:
            xml.writeTextElement(u"v"_s, QString::number(value.number, 'g', 17));
            break;
        case Value::Blank:
            break;
        }
        xml.writeEndElement();
    }
    if (row >= 0)
        xml.writeEndElement();
}

QByteArray writeLink(const WorkbookLink &link, const QHash<QString, QList<Range>> &ranges)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"externalLink"_s);
    xml.writeDefaultNamespace(SpreadsheetNs);
    xml.writeNamespace(OfficeRelsNs, u"r");
    xml.writeStartElement(u"externalBook"_s);
    xml.writeAttribute(OfficeRelsNs, u"id"_s, u"rId1");
    if (!link.sheets.isEmpty()) {
        xml.writeStartElement(u"sheetNames"_s);
        for (const auto &sheet : link.sheets) {
            xml.writeEmptyElement(u"sheetName"_s);
            xml.writeAttribute(u"val"_s, encodeExcelText(sheet.name));
        }
        xml.writeEndElement();
        xml.writeStartElement(u"sheetDataSet"_s);
        qint64 emptyBudget = 200'000;
        for (int index = 0; index < link.sheets.size(); ++index) {
            const auto &sheet = link.sheets.at(index);
            xml.writeStartElement(u"sheetData"_s);
            xml.writeAttribute(u"sheetId"_s, QString::number(index));
            writeSheetCache(xml, referencedCells(sheet, ranges.value(sheet.name.toCaseFolded()), emptyBudget));
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return bytes;
}

QByteArray writeLinkRelationship(const QString &target)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"Relationships"_s);
    xml.writeDefaultNamespace(PackageRelsNs);
    xml.writeEmptyElement(u"Relationship"_s);
    xml.writeAttribute(u"Id"_s, u"rId1");
    xml.writeAttribute(u"Type"_s, ExternalLinkPath);
    xml.writeAttribute(u"Target"_s, target);
    xml.writeAttribute(u"TargetMode"_s, u"External");
    xml.writeEndDocument();
    return bytes;
}

QByteArray originalRelationships(const WorkbookLink &link, const QString &destination)
{
    if (link.target.isEmpty())
        return link.originalRelationships;
    QDomDocument document;
    if (!document.setContent(link.originalRelationships, QDomDocument::ParseOption::UseNamespaceProcessing))
        return link.originalRelationships;
    const auto target = saveWorkbookLinkTarget(link.target, destination);
    for (auto element = document.documentElement().firstChildElement(); !element.isNull(); element = element.nextSiblingElement()) {
        const auto type = element.attribute(u"Type"_s);
        if (element.localName() == u"Relationship" && element.attribute(u"TargetMode"_s) == u"External"
            && (type.endsWith(u"/externalLinkPath") || type.endsWith(u"/externalReference"))) {
            if (element.attribute(u"Target"_s) == target)
                return link.originalRelationships;
            element.setAttribute(u"Target"_s, target);
            return document.toByteArray(-1);
        }
    }
    return link.originalRelationships;
}

}

QString workbookLinkPart(int index)
{
    return u"externalLinks/externalLink%1.xml"_s.arg(index + 1);
}

bool readWorkbookLink(const QByteArray &part, const QByteArray &relationships, const QString &path, WorkbookLink &link)
{
    QXmlStreamReader xml(part);
    if (!xml.readNextStartElement() || xml.name() != u"externalLink")
        return false;
    bool supported = true;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"externalBook") {
            supported = readExternalBook(xml, relationships, path, link) && supported;
        } else {
            supported = false;
            xml.skipCurrentElement();
        }
    }
    if (xml.hasError())
        return false;
    if (!supported || link.target.isEmpty()) {
        link.originalPart = part;
        link.originalRelationships = relationships;
    }
    return true;
}

void writeWorkbookLinks(ZipPackage &parts, const Workbook &book, const QString &path)
{
    if (book.links.isEmpty())
        return;
    QHash<int, QHash<QString, QList<Range>>> ranges;
    for (const auto &sheet : book.sheets) {
        for (const auto &cell : sheet.cells()) {
            for (const auto &reference : externalFormulaReferences(cell.formula))
                ranges[reference.link][reference.sheet.toCaseFolded()].append(reference.range);
        }
    }
    for (int index = 0; index < book.links.size(); ++index) {
        const auto &link = book.links.at(index);
        const auto part = u"xl/"_s + workbookLinkPart(index);
        const auto rels = u"xl/externalLinks/_rels/externalLink%1.xml.rels"_s.arg(index + 1);
        if (!link.originalPart.isEmpty()) {
            parts.insert(part, link.originalPart);
            if (!link.originalRelationships.isEmpty())
                parts.insert(rels, originalRelationships(link, path));
        } else {
            parts.insert(part, writeLink(link, ranges.value(index)));
            parts.insert(rels, writeLinkRelationship(saveWorkbookLinkTarget(link.target, path)));
        }
    }
}

}
