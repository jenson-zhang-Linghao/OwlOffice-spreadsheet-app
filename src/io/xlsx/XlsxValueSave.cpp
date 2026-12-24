#include "io/xlsx/XlsxFile.h"
#include "io/xlsx/XlsxText.h"
#include "model/HomeFormats.h"
#include "ui/UiLanguage.h"

#include <QDomDocument>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr QStringView SpreadsheetNamespace = u"http://schemas.openxmlformats.org/spreadsheetml/2006/main";

QString prefixOf(const QDomElement &element)
{
    const auto name = element.tagName();
    return name.left(name.lastIndexOf(u':') + 1);
}

bool openPart(const QByteArray &bytes, QStringView name, QDomDocument &document)
{
    if (!document.setContent(bytes, QDomDocument::ParseOption::PreserveSpacingOnlyNodes)
        || !document.doctype().name().isEmpty())
        return false;
    const auto root = document.documentElement();
    const auto prefix = prefixOf(root);
    const auto declaration = prefix.isEmpty() ? u"xmlns"_s : u"xmlns:"_s + prefix.chopped(1);
    const auto encoding = document.firstChild().toProcessingInstruction();
    if (encoding.target() == u"xml" && encoding.data().contains(u"encoding", Qt::CaseInsensitive)
        && !encoding.data().contains(u"utf-8", Qt::CaseInsensitive))
        return false;
    return root.tagName() == prefix + name && root.attribute(declaration) == SpreadsheetNamespace;
}

bool valueChanges(const Sheet &original, const Sheet &edited, QMap<CellKey, Value> &changes)
{
    if (original.name != edited.name || original.zoom != edited.zoom || original.showFormulas != edited.showFormulas
        || original.print != edited.print || original.charts != edited.charts)
        return false;
    const auto add = [&](Address address, const Cell &before, const Cell &after) {
        if (before == after)
            return true;
        auto expected = before;
        expected.value = after.value;
        if (expected != after || !after.formula.isEmpty() || after.value.type == Value::Error
            || (after.value.type == Value::Number && !std::isfinite(after.value.number)))
            return false;
        // The column names are also stored in the corresponding table part.
        if (std::ranges::any_of(original.tables, [address](const StyledTable &table) {
            return table.header && address.row == table.range.first.row && table.range.contains(address);
        }))
            return false;
        changes.insert(address.key(), after.value);
        return true;
    };
    for (auto it = original.cells().cbegin(); it != original.cells().cend(); ++it) {
        const auto address = Address::fromKey(it.key());
        if (!add(address, it.value(), edited.cell(address)))
            return false;
    }
    for (auto it = edited.cells().cbegin(); it != edited.cells().cend(); ++it) {
        if (original.cells().contains(it.key()))
            continue;
        const auto address = Address::fromKey(it.key());
        if (!add(address, original.cell(address), it.value()))
            return false;
    }
    return true;
}

bool plainTextItem(const QDomElement &item, const QString &prefix)
{
    const auto text = item.firstChildElement();
    return text.tagName() == prefix + u"t" && text.firstChildElement().isNull() && text.nextSiblingElement().isNull();
}

bool replaceValue(QDomDocument &document, QDomElement &cell, const Value &value, const QString &prefix,
                  QSet<int> &sharedItems)
{
    const auto type = cell.attribute(u"t"_s);
    const auto content = cell.firstChildElement();
    if (cell.hasAttribute(u"cm"_s) || cell.hasAttribute(u"vm"_s) || cell.hasAttribute(u"ph"_s)
        || !content.nextSiblingElement().isNull())
        return false;
    if (type == u"inlineStr") {
        if (content.tagName() != prefix + u"is" || !plainTextItem(content, prefix))
            return false;
    } else {
        if ((!type.isEmpty() && type != u"n" && type != u"b" && type != u"s")
            || (!content.isNull() && (content.tagName() != prefix + u"v" || !content.firstChildElement().isNull())))
            return false;
        if (type == u"s") {
            bool valid = false;
            const auto index = content.text().toInt(&valid);
            if (!valid || index < 0)
                return false;
            sharedItems.insert(index);
        }
    }
    if (!content.isNull())
        cell.removeChild(content);
    cell.removeAttribute(u"t"_s);

    if (value.type == Value::Text) {
        cell.setAttribute(u"t"_s, u"inlineStr"_s);
        auto item = document.createElement(prefix + u"is");
        auto text = document.createElement(prefix + u"t");
        text.setAttribute(u"xml:space"_s, u"preserve"_s);
        text.appendChild(document.createTextNode(xlsx::encodeExcelText(value.text)));
        item.appendChild(text);
        cell.appendChild(item);
    } else if (value.type != Value::Blank) {
        auto element = document.createElement(prefix + u"v");
        const auto text = value.type == Value::Boolean ? (value.number ? u"1"_s : u"0"_s)
                                                        : QString::number(value.number, 'g', 17);
        if (value.type == Value::Boolean)
            cell.setAttribute(u"t"_s, u"b"_s);
        element.appendChild(document.createTextNode(text));
        cell.appendChild(element);
    }
    return true;
}

bool refreshNumericCache(QDomDocument &document, QDomElement &cell, const QDomElement &formula,
                         const Value &result, const QString &prefix)
{
    const auto type = cell.attribute(u"t"_s);
    if (formula.isNull() || (!type.isEmpty() && type != u"n")
        || cell.hasAttribute(u"cm"_s) || cell.hasAttribute(u"vm"_s))
        return false;
    const auto name = prefix + u"v";
    const auto oldValue = formula.nextSiblingElement();
    if (!oldValue.isNull() && (oldValue.tagName() != name || !oldValue.nextSiblingElement().isNull()))
        return false;
    auto value = document.createElement(name);
    value.appendChild(document.createTextNode(QString::number(result.number, 'g', 17)));
    if (oldValue.isNull())
        cell.insertAfter(value, formula);
    else
        cell.replaceChild(value, oldValue);
    return true;
}

bool updateWorksheet(QByteArray &bytes, const QMap<CellKey, Value> &changes,
                     const SheetResults &caches, QSet<int> &sharedItems)
{
    QDomDocument document;
    if (!openPart(bytes, u"worksheet", document))
        return false;
    const auto sheet = document.documentElement();
    const auto prefix = prefixOf(sheet);
    const auto cellName = prefix + u"c";
    const auto formulaName = prefix + u"f";
    const auto rowName = prefix + u"row";
    const auto data = sheet.firstChildElement(prefix + u"sheetData");
    QSet<CellKey> replaced;
    bool refreshedCache = false;
    for (auto row = data.firstChildElement(rowName); !row.isNull(); row = row.nextSiblingElement(rowName)) {
        for (auto cell = row.firstChildElement(cellName); !cell.isNull(); cell = cell.nextSiblingElement(cellName)) {
            const auto formula = cell.firstChildElement(formulaName);
            const auto kind = formula.attribute(u"t"_s);
            if (!kind.isEmpty() && kind != u"normal" && kind != u"shared") {
                if (!changes.isEmpty())
                    return false;
                continue;
            }
            const auto address = Address::parse(cell.attribute(u"r"_s));
            if (!address.isValid())
                continue;
            if (const auto change = changes.constFind(address.key()); change != changes.cend()) {
                if (replaced.contains(address.key())
                    || !replaceValue(document, cell, change.value(), prefix, sharedItems))
                    return false;
                replaced.insert(address.key());
            } else if (const auto cache = caches.constFind(address.key()); cache != caches.cend()) {
                refreshedCache |= refreshNumericCache(document, cell, formula, cache.value(), prefix);
            }
        }
    }
    if (replaced.size() != changes.size())
        return false;
    if (!replaced.isEmpty() || refreshedCache)
        bytes = document.toByteArray(-1);
    return true;
}

bool updateSharedStrings(QByteArray &bytes, QSet<int> items)
{
    QDomDocument document;
    if (!openPart(bytes, u"sst", document))
        return false;
    auto root = document.documentElement();
    const auto prefix = prefixOf(root);
    const auto itemName = prefix + u"si";
    int index = 0;
    for (auto item = root.firstChildElement(itemName); !items.isEmpty() && !item.isNull(); item = item.nextSiblingElement(itemName)) {
        if (items.remove(index) && !plainTextItem(item, prefix))
            return false;
        ++index;
    }
    if (!items.isEmpty())
        return false;
    if (root.hasAttribute(u"count"_s) || root.hasAttribute(u"uniqueCount"_s)) {
        // Existing indices may still be referenced by other cells. Keep the entries
        // and omit the optional counts after moving a reference to an inline string.
        root.removeAttribute(u"count"_s);
        root.removeAttribute(u"uniqueCount"_s);
        bytes = document.toByteArray(-1);
    }
    return true;
}

bool requestExcelRecalculation(QByteArray &bytes, bool &automatic)
{
    QDomDocument document;
    if (!openPart(bytes, u"workbook", document))
        return false;
    auto root = document.documentElement();
    const auto prefix = prefixOf(root);
    auto calculation = root.firstChildElement(prefix + u"calcPr");
    automatic = calculation.attribute(u"calcMode"_s) != u"manual";
    if (!automatic)
        return true;
    if (calculation.isNull()) {
        calculation = document.createElement(prefix + u"calcPr");
        calculation.setAttribute(u"calcId"_s, u"0"_s);
        // calcPr follows definedNames. These optional elements may follow calcPr.
        const QStringList following{u"oleSize"_s, u"customWorkbookViews"_s, u"pivotCaches"_s, u"smartTagPr"_s,
                                    u"smartTagTypes"_s, u"webPublishing"_s, u"fileRecoveryPr"_s,
                                    u"webPublishObjects"_s, u"extLst"_s};
        QDomElement successor;
        for (auto child = root.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
            if (child.tagName().startsWith(prefix) && following.contains(child.tagName().mid(prefix.size()))) {
                successor = child;
                break;
            }
        }
        if (successor.isNull())
            root.appendChild(calculation);
        else
            root.insertBefore(calculation, successor);
    } else if (calculation.attribute(u"fullCalcOnLoad"_s) == u"1") {
        return true;
    }
    calculation.setAttribute(u"fullCalcOnLoad"_s, u"1"_s);
    bytes = document.toByteArray(-1);
    return true;
}

}

bool matchesXlsxSource(const QString &path, const XlsxSource &source, QString &error)
{
    ZipPackage current;
    if (!readZip(path, current, error))
        return false;
    if (current == source.parts)
        return true;
    error = uiText(u"原文件已被其他程序修改。请重新打开文件，或将当前编辑另存到其他位置。");
    return false;
}

XlsxValueSave saveXlsxValues(const QString &path, const Workbook &book, XlsxSource &source, QString &error)
{
    using Result = XlsxValueSave;
    if (source.parts.isEmpty() || book.protectedDocument || book.sheets.size() != source.worksheetParts.size()
        || book.definedNames != source.baseline.definedNames)
        return Result::RequiresRewrite;
    QList<QMap<CellKey, Value>> changes(book.sheets.size());
    for (int i = 0; i < book.sheets.size(); ++i) {
        if (!valueChanges(source.baseline.sheets.at(i), book.sheets.at(i), changes[i]))
            return Result::RequiresRewrite;
    }
    if (std::ranges::all_of(changes, [](const auto &sheet) { return sheet.isEmpty(); }))
        return matchesXlsxSource(path, source, error) ? Result::Saved : Result::Failed;

    for (auto it = source.parts.cbegin(); it != source.parts.cend(); ++it) {
        if (it.key().startsWith(u"_xmlsignatures/", Qt::CaseInsensitive))
            return Result::RequiresRewrite;
    }

    if (std::ranges::any_of(book.sheets, [](const Sheet &sheet) { return sheet.filter.isActive(); })) {
        const auto currentValues = calculate(book);
        const auto previousValues = calculate(source.baseline);
        for (int i = 0; i < book.sheets.size(); ++i) {
            const auto &sheet = book.sheets.at(i);
            if (sheet.filter.isActive()
                && filteredRows(sheet, currentValues, i, {}, book.date1904) != filteredRows(source.baseline.sheets.at(i), previousValues, i, {}, source.baseline.date1904))
                return Result::RequiresRewrite;
        }
    }

    auto updated = source.parts;
    bool automatic = false;
    if (!requestExcelRecalculation(updated[source.workbookPart], automatic))
        return Result::RequiresRewrite;
    QList<SheetResults> refresh(book.sheets.size());
    if (automatic && book.links.isEmpty()) {
        const auto previous = calculateReliable(source.baseline);
        const auto current = calculateReliable(book);
        for (int i = 0; i < current.size(); ++i) {
            for (auto it = current.at(i).cbegin(); it != current.at(i).cend(); ++it) {
                const auto &value = it.value();
                if (value.type == Value::Number && std::isfinite(value.number)
                    && previous.at(i).contains(it.key()) && previous.at(i).value(it.key()) != value)
                    refresh[i].insert(it.key(), value);
            }
        }
    }
    QSet<int> sharedItems;
    for (int i = 0; i < changes.size(); ++i) {
        if (changes.at(i).isEmpty() && refresh.at(i).isEmpty())
            continue;
        auto &part = updated[source.worksheetParts.at(i)];
        if (!updateWorksheet(part, changes.at(i), refresh.at(i), sharedItems) && !changes.at(i).isEmpty())
            return Result::RequiresRewrite;
    }
    if (!sharedItems.isEmpty() && (source.sharedStringsPart.isEmpty()
                               || !updateSharedStrings(updated[source.sharedStringsPart], sharedItems)))
        return Result::RequiresRewrite;
    if (!matchesXlsxSource(path, source, error))
        return Result::Failed;
    if (!writeZip(path, updated, error))
        return Result::Failed;
    source.parts = std::move(updated);
    source.baseline = book;
    return Result::Saved;
}

}
