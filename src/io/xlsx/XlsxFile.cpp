#include "io/xlsx/XlsxFile.h"

#include <QBuffer>
#include "ui/UiLanguage.h"
#include "io/xlsx/XlsxStyles.h"
#include "io/xlsx/XlsxHome.h"
#include "io/xlsx/XlsxPictures.h"
#include "io/xlsx/XlsxCharts.h"
#include "io/xlsx/XlsxLinks.h"
#include "io/xlsx/XlsxPrintSettings.h"
#include "io/xlsx/XlsxText.h"
#include "io/zip/ZipPackage.h"
#include "formula/References.h"
#include "model/NumberFormat.h"
#include "model/HomeFormats.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

using namespace xlsx;
constexpr auto ManualVisibilityNs = u"urn:hump-office:spreadsheet:manual-row-visibility";
constexpr auto ChartTrackingUri = u"{140A7094-0E35-4892-8432-C4D2E57EDEB5}";
constexpr auto Excel2013Ns = u"http://schemas.microsoft.com/office/spreadsheetml/2010/11/main";
constexpr QStringView AdvancedWorkbook = u"名称、数据透视表或工作簿扩展";
constexpr QStringView AdvancedPrinting = u"部分打印设置";

struct Relationship
{
    QString type;
    QString part;
};

QString siblingRelationships(const QString &source)
{
    const auto slash = source.lastIndexOf(u'/');
    return source.left(slash + 1) + u"_rels/"_s + source.sliced(slash + 1) + u".rels"_s;
}

QMap<QString, Relationship> relationships(const ZipPackage &parts, const QString &source = {})
{
    const auto path = source.isEmpty() ? u"_rels/.rels"_s : siblingRelationships(source);
    QMap<QString, Relationship> result;
    QXmlStreamReader xml(parts.value(path));
    if (!xml.readNextStartElement() || xml.name() != u"Relationships")
        return result;
    const auto directory = source.left(source.lastIndexOf(u'/') + 1);
    while (xml.readNextStartElement()) {
        const auto attrs = xml.attributes();
        if (xml.name() == u"Relationship" && attrs.value(u"TargetMode") != u"External") {
            const auto target = QUrl::fromPercentEncoding(attrs.value(u"Target").toUtf8());
            const auto part = QDir::cleanPath(target.startsWith(u'/') ? target.sliced(1) : directory + target);
            if (parts.contains(part)) {
                result.insert(attrs.value(u"Id").toString(),
                              {attrs.value(u"Type").toString().section(u'/', -1), part});
            }
        }
        xml.skipCurrentElement();
    }
    return result;
}

QString partOfType(const QMap<QString, Relationship> &rels, QStringView type)
{
    for (const auto &rel : rels) {
        if (rel.type == type)
            return rel.part;
    }
    return {};
}

QString readString(QXmlStreamReader &xml, Workbook &book)
{
    QString result;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"t") {
            result += decodeExcelText(xml.readElementText());
        } else if (xml.name() == u"r") {
            book.compatibility.insert(uiText(u"单元格富文本"));
            result += readString(xml, book);
        } else {
            xml.skipCurrentElement();
        }
    }
    return result;
}

bool readSharedStrings(const QByteArray &bytes, QList<QString> &strings, Workbook &book, QString &error,
                       std::stop_token stop)
{
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"sst") {
        error = uiText(u"无法读取 XLSX 字符串表。");
        return false;
    }
    while (xml.readNextStartElement()) {
        if (stop.stop_requested())
            return false;
        if (xml.name() == u"si")
            strings.append(readString(xml, book));
        else
            xml.skipCurrentElement();
    }
    if (xml.hasError()) {
        error = xml.errorString();
        return false;
    }
    return true;
}

bool flag(QStringView text)
{
    return text == u"1" || text == u"true";
}

int pixelDimension(double units, double factor, double padding, int maximum, int fallback)
{
    if (!std::isfinite(units) || units <= 0)
        return fallback;
    return int(qBound(1.0, std::round(units * factor + padding), double(maximum)));
}

int styleIndex(QStringView value, const Workbook &book, int fallback = 0)
{
    bool ok = false;
    const auto index = value.toInt(&ok);
    return ok && index >= 0 && index < book.styles.size() ? index : fallback;
}

Value parseValue(QStringView type, const QString &text, const QList<QString> &strings, bool date1904)
{
    if (type == u"inlineStr" || type == u"str")
        return Value::string(text);
    if (type == u"s") {
        bool ok = false;
        const auto index = text.toInt(&ok);
        return ok && index >= 0 && index < strings.size()
            ? Value::string(strings.at(index)) : Value::error(u"#VALUE!"_s);
    }
    if (text.isEmpty())
        return {};
    if (type == u"e") return Value::error(text);
    if (type == u"b") return Value::boolean(flag(text));
    if (type == u"d") {
        const auto dateTime = QDateTime::fromString(text, Qt::ISODate);
        const auto date = dateTime.isValid() ? dateTime.date() : QDate::fromString(text, Qt::ISODate);
        const auto days = excelDateSerial(date, date1904);
        if (!days)
            return Value::string(text);
        return Value::numeric(*days + (dateTime.isValid() ? dateTime.time().msecsSinceStartOfDay() / 86'400'000.0 : 0));
    }
    bool ok = false;
    const auto number = text.toDouble(&ok);
    return ok ? Value::numeric(number) : Value::string(text);
}

struct SharedFormula
{
    QString formula;
    Address origin;
};

struct SharedFollower
{
    int id;
    Cell cell;
};

class WorksheetReader
{
public:
    WorksheetReader(const QByteArray &bytes, Workbook &book, Sheet &sheet, const QList<QString> &strings,
                    const QList<CellStyle> &differential, bool knownNoteDrawing, bool knownTables,
                    QSet<int> &manualFiltered, QString &drawingId, QString &printerId, std::stop_token stop,
                    WorkbookReadProgress *progress, qsizetype parsedBytes, qsizetype totalBytes)
        : m_book(book), m_sheet(sheet), m_strings(strings), m_differential(differential),
          m_knownNoteDrawing(knownNoteDrawing), m_knownTables(knownTables), m_manualFiltered(manualFiltered),
          m_drawingId(drawingId), m_printerId(printerId), m_stop(stop),
          m_progress(progress), m_parsedBytes(parsedBytes), m_totalBytes(totalBytes)
    {
        m_input.setData(bytes);
        m_input.open(QIODevice::ReadOnly);
        m_xml.setDevice(&m_input);
    }

    bool read(QString &error)
    {
        if (!m_xml.readNextStartElement() || m_xml.name() != u"worksheet") {
            error = uiText(u"工作表“%1”的 XML 无效。").arg(m_sheet.name);
            return false;
        }
        while (m_xml.readNextStartElement()) {
            if (m_stop.stop_requested())
                return false;
            const auto name = m_xml.name();
            if (name == u"sheetData") {
                readRows();
                if (m_stop.stop_requested())
                    return false;
            } else if (name == u"cols") {
                readColumns();
            } else if (name == u"mergeCells") {
                readMerges();
            } else if (name == u"sheetViews") {
                readViews();
            } else if (name == u"dataValidations") {
                if (!readValidations(m_xml, m_sheet.validations))
                    m_book.compatibility.insert(uiText(u"数据验证规则"));
            } else if (name == u"autoFilter") {
                if (!readFilter(m_xml, m_sheet.filter))
                    m_book.compatibility.insert(uiText(u"高级筛选或排序设置"));
            } else if (name == u"conditionalFormatting") {
                if (!readConditionalFormats(m_xml, m_differential, m_rules))
                    m_book.compatibility.insert(uiText(u"高级条件格式"));
            } else if (name == u"extLst") {
                readExtensions();
            } else if (name == u"sheetPr") {
                readSheetProperties();
            } else if (name == u"headerFooter") {
                while (m_xml.readNextStartElement()) {
                    if (!m_xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed().isEmpty())
                        m_book.compatibility.insert(uiText(AdvancedPrinting));
                }
            } else if (name == u"rowBreaks" || name == u"colBreaks") {
                const bool rows = name == u"rowBreaks";
                if (!readPrintBreaks(m_xml, rows ? m_sheet.print.rowBreaks : m_sheet.print.columnBreaks, rows))
                    m_book.compatibility.insert(uiText(AdvancedPrinting));
            } else if (name == u"pageMargins" || name == u"pageSetup" || name == u"printOptions") {
                readPrintProperty(name);
            } else {
                readProperty(name);
                m_xml.skipCurrentElement();
            }
        }
        if (m_xml.hasError()) {
            error = uiText(u"工作表“%1”读取失败（%2）。").arg(m_sheet.name, m_xml.errorString());
            return false;
        }
        std::stable_sort(m_rules.begin(), m_rules.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (auto &entry : m_rules)
            m_sheet.conditionalFormats.append(std::move(entry.second));
        for (auto it = m_sharedFollowers.cbegin(); it != m_sharedFollowers.cend(); ++it) {
            if (m_stop.stop_requested())
                return false;
            const auto base = m_shared.constFind(it->id);
            if (base == m_shared.cend()) {
                error = uiText(u"工作表“%1”中的共享公式缺少源单元格。").arg(m_sheet.name);
                return false;
            }
            const auto address = Address::fromKey(it.key());
            auto cell = it->cell;
            cell.formula = shiftFormula(base->formula,
                address.row - base->origin.row, address.column - base->origin.column);
            m_sheet.setCell(address, std::move(cell));
        }
        return true;
    }

private:
    void readSheetProperties()
    {
        while (m_xml.readNextStartElement()) {
            if (m_xml.name() == u"pageSetUpPr") {
                if (!readPageAttributes(m_xml, m_sheet.print.pageProperties))
                    m_book.compatibility.insert(uiText(AdvancedPrinting));
            } else {
                m_xml.skipCurrentElement();
            }
        }
    }

    void readPrintProperty(QStringView name)
    {
        auto &attributes = name == u"pageMargins" ? m_sheet.print.margins
            : name == u"pageSetup" ? m_sheet.print.setup : m_sheet.print.options;
        auto *printer = name == u"pageSetup" ? &m_printerId : nullptr;
        if (!readPageAttributes(m_xml, attributes, printer))
            m_book.compatibility.insert(uiText(AdvancedPrinting));
    }

    void readProperty(QStringView name)
    {
        const auto attrs = m_xml.attributes();
        if (name == u"sheetFormatPr") {
            m_sheet.defaultRowHeight = pixelDimension(attrs.value(u"defaultRowHeight").toDouble(), 4.0 / 3, 0, 546, 26);
            m_sheet.defaultColumnWidth = pixelDimension(attrs.value(u"defaultColWidth").toDouble(), 7, 5, 1790, 104);
            if (flag(attrs.value(u"zeroHeight")))
                m_book.compatibility.insert(uiText(u"工作表默认隐藏行"));
        } else if (name == u"sheetProtection" && flag(attrs.value(u"sheet"))) {
            m_book.protectedDocument = true;
        } else if (name == u"sortState") {
            m_book.compatibility.insert(uiText(u"高级筛选或排序设置"));
        } else if (name == u"hyperlinks") {
            m_book.compatibility.insert(uiText(u"单元格超链接"));
        } else if (name == u"drawing" && m_drawingId.isEmpty() && !attrs.value(OfficeRelsNs, u"id").isEmpty()) {
            m_drawingId = attrs.value(OfficeRelsNs, u"id").toString();
        } else if (name == u"drawing" || (name == u"legacyDrawing" && !m_knownNoteDrawing) || (name == u"tableParts" && !m_knownTables)
                   || name == u"picture" || name == u"oleObjects" || name == u"controls") {
            m_book.compatibility.insert(uiText(u"图表、图片、批注、表格对象或控件"));
        } else if (name == u"legacyDrawingHF") {
            m_book.compatibility.insert(uiText(AdvancedPrinting));
        } else if (name == u"AlternateContent" || name == u"protectedRanges"
                   || name == u"scenarios" || name == u"customSheetViews" || name == u"sheetCalcPr") {
            m_book.compatibility.insert(uiText(u"扩展工作表设置"));
        }
    }

    void readViews()
    {
        while (m_xml.readNextStartElement()) {
            if (m_xml.name() != u"sheetView") {
                m_xml.skipCurrentElement();
                continue;
            }
            const auto attrs = m_xml.attributes();
            m_sheet.gridLines = attrs.value(u"showGridLines") != u"0" && attrs.value(u"showGridLines") != u"false";
            m_sheet.headings = attrs.value(u"showRowColHeaders") != u"0" && attrs.value(u"showRowColHeaders") != u"false";
            m_sheet.showFormulas = flag(attrs.value(u"showFormulas"));
            const auto zoom = attrs.value(u"zoomScale").toInt();
            if (zoom > 0)
                m_sheet.zoom = qBound(MinSheetZoom, zoom, MaxSheetZoom);
            const auto view = attrs.value(u"view");
            if (flag(attrs.value(u"rightToLeft")) || (!view.isEmpty() && view != u"normal"))
                m_book.compatibility.insert(uiText(u"工作表视图设置"));
            while (m_xml.readNextStartElement()) {
                if (m_xml.name() == u"pane") {
                    const auto attrs = m_xml.attributes();
                    const auto state = attrs.value(u"state");
                    if (state == u"frozen" || state == u"frozenSplit") {
                        const Address freeze{attrs.value(u"ySplit").toInt(), attrs.value(u"xSplit").toInt()};
                        if (freeze.isValid())
                            m_sheet.freeze = freeze;
                    } else {
                        m_book.compatibility.insert(uiText(u"拆分窗格"));
                    }
                }
                m_xml.skipCurrentElement();
            }
        }
    }

    void readExtensions()
    {
        while (m_xml.readNextStartElement()) {
            if (m_xml.attributes().value(u"uri") != ManualVisibilityNs) {
                m_book.compatibility.insert(uiText(u"扩展工作表设置"));
                m_xml.skipCurrentElement();
                continue;
            }
            while (m_xml.readNextStartElement()) {
                if (m_xml.name() == u"manualHiddenRows" && m_xml.namespaceUri() == ManualVisibilityNs) {
                    const auto rows = m_xml.readElementText().split(u' ', Qt::SkipEmptyParts);
                    for (const auto &row : rows) {
                        const int index = row.toInt() - 1;
                        if (index >= 0 && index < MaxRows)
                            m_manualFiltered.insert(index);
                    }
                } else {
                    m_xml.skipCurrentElement();
                }
            }
        }
    }

    void readColumns()
    {
        while (m_xml.readNextStartElement()) {
            const auto attrs = m_xml.attributes();
            const int start = qMax(1, attrs.value(u"min").toInt());
            const int last = qMin(MaxColumns, attrs.value(u"max").toInt());
            const auto width = pixelDimension(attrs.value(u"width").toDouble(), 7, 5, 1790, 0);
            const auto style = styleIndex(attrs.value(u"style"), m_book);
            const bool hidden = flag(attrs.value(u"hidden"));
            if (attrs.value(u"outlineLevel").toInt() || flag(attrs.value(u"collapsed")))
                m_book.compatibility.insert(uiText(u"行列分组"));
            for (int column = start - 1; column < last; ++column) {
                if (width)
                    m_sheet.columnWidths.insert(column, width);
                if (style)
                    m_sheet.columnStyles.insert(column, style);
                if (hidden)
                    m_sheet.hiddenColumns.insert(column);
            }
            m_xml.skipCurrentElement();
        }
    }

    void readMerges()
    {
        while (m_xml.readNextStartElement()) {
            const auto merge = Range::parse(m_xml.attributes().value(u"ref"));
            if (merge.size() > 1) {
                if (m_sheet.merges().size() >= 20'000) {
                    m_xml.raiseError(uiText(u"工作表合并区域过多。"));
                    return;
                }
                if (!m_sheet.addMerge(merge)) {
                    m_xml.raiseError(uiText(u"工作表包含相互重叠的合并区域。"));
                    return;
                }
            }
            m_xml.skipCurrentElement();
        }
    }

    void readRows()
    {
        int previousRow = -1;
        int loaded = 0;
        while (!m_stop.stop_requested() && m_xml.readNextStartElement()) {
            if (m_progress && (++loaded % 128 == 0))
                m_progress->report(m_parsedBytes + m_input.pos(), m_totalBytes);
            if (m_xml.name() != u"row") {
                m_xml.skipCurrentElement();
                continue;
            }
            const auto attrs = m_xml.attributes();
            const int row = attrs.hasAttribute(u"r") ? attrs.value(u"r").toInt() - 1 : previousRow + 1;
            if (row < 0 || row >= MaxRows) {
                m_xml.raiseError(uiText(u"工作表包含越界行。"));
                return;
            }
            previousRow = row;
            const auto height = pixelDimension(attrs.value(u"ht").toDouble(), 4.0 / 3, 0, 546, 0);
            if (height)
                m_sheet.rowHeights.insert(row, height);
            if (flag(attrs.value(u"hidden")))
                m_sheet.hiddenRows.insert(row);
            const auto style = styleIndex(attrs.value(u"s"), m_book);
            if (style || (attrs.hasAttribute(u"s") && flag(attrs.value(u"customFormat"))))
                m_sheet.rowStyles.insert(row, style);
            if (attrs.value(u"outlineLevel").toInt() || flag(attrs.value(u"collapsed")))
                m_book.compatibility.insert(uiText(u"行列分组"));
            int previousColumn = -1;
            while (!m_stop.stop_requested() && m_xml.readNextStartElement()) {
                if (m_xml.name() != u"c") {
                    m_xml.skipCurrentElement();
                    continue;
                }
                const auto ref = m_xml.attributes().value(u"r");
                const auto address = ref.isEmpty() ? Address{row, previousColumn + 1} : Address::parse(ref);
                if (!address.isValid() || address.row != row) {
                    m_xml.raiseError(uiText(u"工作表包含无效的单元格地址。"));
                    return;
                }
                previousColumn = address.column;
                readCell(address);
            }
        }
    }

    void readCell(Address address)
    {
        const auto attrs = m_xml.attributes();
        const auto type = attrs.value(u"t");
        Cell cell;
        cell.style = styleIndex(attrs.value(u"s"), m_book, m_sheet.inheritedStyle(address));
        QString text;
        std::optional<int> sharedFollower;
        if (attrs.hasAttribute(u"cm") || attrs.hasAttribute(u"vm"))
            m_book.compatibility.insert(uiText(u"单元格扩展元数据"));
        while (m_xml.readNextStartElement()) {
            if (m_xml.name() == u"v") {
                text = m_xml.readElementText();
                if (type == u"str")
                    text = decodeExcelText(text);
            } else if (m_xml.name() == u"is") {
                text = readString(m_xml, m_book);
            } else if (m_xml.name() == u"f") {
                const auto options = m_xml.attributes();
                const auto kind = options.value(u"t");
                cell.formula = m_xml.readElementText();
                if (kind == u"shared") {
                    const auto id = options.value(u"si").toInt();
                    if (cell.formula.isEmpty())
                        sharedFollower = id;
                    else
                        m_shared.insert(id, {cell.formula, address});
                } else if (!kind.isEmpty() && kind != u"normal") {
                    m_book.compatibility.insert(uiText(u"数组公式或模拟运算表"));
                }
            } else {
                m_xml.skipCurrentElement();
            }
        }
        const auto value = parseValue(type, text, m_strings, m_book.date1904);
        if (type == u"d" && value.type == Value::Number
            && numberFormatKind(m_book.style(cell.style).numberFormat) == NumberFormatKind::General) {
            auto style = m_book.style(cell.style);
            style.numberFormat = text.contains(u'T') ? u"yyyy-mm-dd hh:mm:ss"_s : u"yyyy-mm-dd"_s;
            cell.style = m_book.registerStyle(style);
        }
        if (sharedFollower && cell.formula.isEmpty()) {
            cell.savedResult = value;
            m_sharedFollowers.insert(address.key(), {*sharedFollower, std::move(cell)});
            return;
        }
        if (cell.formula.isEmpty())
            cell.value = value;
        else
            cell.savedResult = value;
        m_sheet.setCell(address, std::move(cell));
    }

    QBuffer m_input;
    QXmlStreamReader m_xml;
    Workbook &m_book;
    Sheet &m_sheet;
    const QList<QString> &m_strings;
    const QList<CellStyle> &m_differential;
    bool m_knownNoteDrawing;
    bool m_knownTables;
    QSet<int> &m_manualFiltered;
    QString &m_drawingId;
    QString &m_printerId;
    std::stop_token m_stop;
    WorkbookReadProgress *m_progress;
    qsizetype m_parsedBytes;
    qsizetype m_totalBytes;
    QList<std::pair<int, ConditionalFormat>> m_rules;
    QMap<int, SharedFormula> m_shared;
    QMap<CellKey, SharedFollower> m_sharedFollowers;
};

struct SheetPart
{
    QString name;
    QString id;
    Sheet::Visibility visibility;
    SheetPrintSettings print;
};

void readDefinedNames(QXmlStreamReader &xml, Workbook &book, QList<SheetPart> &sheets)
{
    while (xml.readNextStartElement()) {
        const auto attrs = xml.attributes();
        const auto name = attrs.value(u"name").toString();
        bool valid = false;
        const int scope = attrs.value(u"localSheetId").toInt(&valid);
        const bool local = attrs.hasAttribute(u"localSheetId");
        const bool validScope = valid && scope >= 0 && scope < sheets.size();
        const bool titles = name == u"_xlnm.Print_Titles";
        if (xml.name() != u"definedName") {
            book.compatibility.insert(uiText(u"定义名称"));
            xml.skipCurrentElement();
            continue;
        }
        auto formula = xml.readElementText(QXmlStreamReader::SkipChildElements).trimmed();
        if (titles || name == u"_xlnm.Print_Area") {
            if (!validScope || !readPrintRanges(formula, sheets.at(scope).name, titles, sheets[scope].print))
                book.compatibility.insert(uiText(AdvancedPrinting));
            continue;
        }
        // Preserve the standard filter database name alongside the worksheet's filter.
        const bool filterDatabase = name.compare(u"_xlnm._FilterDatabase", Qt::CaseInsensitive) == 0;
        const auto enabled = [&attrs](QStringView key) {
            const auto value = attrs.value(key);
            return value == u"1" || value == u"true" || value == u"on";
        };
        const bool advanced = enabled(u"function") || enabled(u"vbProcedure") || enabled(u"xlm")
            || attrs.value(u"functionGroupId").toUInt() != 0 || enabled(u"workbookParameter");
        if (name.isEmpty() || formula.isEmpty() || (local && !validScope) || advanced
            || (name.startsWith(u"_xlnm.", Qt::CaseInsensitive) && (!filterDatabase || !validScope))) {
            book.compatibility.insert(uiText(u"定义名称"));
            continue;
        }
        if (formula.startsWith(u'='))
            formula = formula.sliced(1).trimmed();
        book.definedNames.append({name, std::move(formula), validScope ? sheets.at(scope).name : QString{},
                                  attrs.value(u"comment").toString(), filterDatabase || enabled(u"hidden")});
    }
}

void readBookExtensions(QXmlStreamReader &xml, Workbook &book)
{
    while (xml.readNextStartElement()) {
        if (xml.name() != u"ext" || xml.attributes().value(u"uri").compare(ChartTrackingUri, Qt::CaseInsensitive) != 0) {
            book.compatibility.insert(uiText(AdvancedWorkbook));
            xml.skipCurrentElement();
            continue;
        }
        bool known = false;
        while (xml.readNextStartElement()) {
            if (!known && !book.chartTrackingRefBase.has_value() && xml.name() == u"workbookPr" && xml.namespaceUri() == Excel2013Ns) {
                QMap<QString, QString> attributes;
                const bool supported = readPageAttributes(xml, attributes);
                const auto setting = attributes.value(u"chartTrackingRefBase"_s);
                if (supported && attributes.size() == 1 && (flag(setting) || setting == u"0" || setting == u"false")) {
                    book.chartTrackingRefBase = flag(setting);
                    known = true;
                    continue;
                }
            } else {
                xml.skipCurrentElement();
            }
            book.compatibility.insert(uiText(AdvancedWorkbook));
        }
        if (!known)
            book.compatibility.insert(uiText(AdvancedWorkbook));
    }
}

bool readBook(const QByteArray &bytes, Workbook &book, QList<SheetPart> &sheets, QStringList &linkIds, QString &error)
{
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"workbook") {
        error = uiText(u"工作簿 XML 无效。");
        return false;
    }
    while (xml.readNextStartElement()) {
        const auto name = xml.name();
        const auto attrs = xml.attributes();
        if (name == u"sheets") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"sheet") {
                    const auto attributes = xml.attributes();
                    const auto state = attributes.value(u"state");
                    const auto visibility = state == u"veryHidden" ? Sheet::VeryHidden
                        : state == u"hidden" ? Sheet::Hidden : Sheet::Visible;
                    QString id;
                    for (const auto &attribute : attributes) {
                        if (attribute.name() == u"id" && attribute.prefix() == u"r")
                            id = attribute.value().toString();
                        else if (attribute.name() == u"id" && attribute.namespaceUri().endsWith(u"/relationships"))
                            id = attribute.value().toString();
                    }
                    sheets.append({attributes.value(u"name").toString(), id, visibility});
                }
                xml.skipCurrentElement();
            }
        } else if (name == u"bookViews") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"workbookView")
                    book.active = xml.attributes().value(u"activeTab").toInt();
                xml.skipCurrentElement();
            }
        } else if (name == u"externalReferences") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"externalReference") {
                    QString id;
                    for (const auto &attribute : xml.attributes()) {
                        if (attribute.name() == u"id" && attribute.namespaceUri().endsWith(u"/relationships"))
                            id = attribute.value().toString();
                    }
                    linkIds.append(id);
                }
                xml.skipCurrentElement();
            }
        } else if (name == u"definedNames") {
            readDefinedNames(xml, book, sheets);
        } else if (name == u"extLst") {
            readBookExtensions(xml, book);
        } else {
            if (name == u"workbookPr")
                book.date1904 = flag(attrs.value(u"date1904"));
            else if (name == u"workbookProtection")
                book.protectedDocument |= flag(attrs.value(u"lockStructure")) || flag(attrs.value(u"lockWindows"))
                    || flag(attrs.value(u"lockRevision"));
            else if (name == u"fileSharing")
                book.protectedDocument |= flag(attrs.value(u"readOnlyRecommended"))
                    || attrs.hasAttribute(u"reservationPassword") || attrs.hasAttribute(u"hashValue");
            else if (name == u"pivotCaches")
                book.compatibility.insert(uiText(AdvancedWorkbook));
            xml.skipCurrentElement();
        }
    }
    if (xml.hasError() || sheets.isEmpty()) {
        error = uiText(u"工作簿没有可读取的工作表。");
        return false;
    }
    return true;
}

template<class Body>
QByteArray xmlPart(Body write)
{
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.writeStartDocument();
    write(xml);
    xml.writeEndDocument();
    return data;
}

void attr(QXmlStreamWriter &xml, const QString &key, int value)
{
    xml.writeAttribute(key, QString::number(value));
}

void relationship(QXmlStreamWriter &xml, const QString &id, const QString &type, const QString &target)
{
    xml.writeEmptyElement(u"Relationship"_s);
    xml.writeAttribute(u"Id"_s, id);
    xml.writeAttribute(u"Type"_s, type.contains(u"://") ? type : QString(OfficeRelsNs) + u'/' + type);
    xml.writeAttribute(u"Target"_s, target);
}

QString sheetId(int i)
{
    return u"rId%1"_s.arg(i + 1);
}

QString sheetPart(int i)
{
    return u"worksheets/sheet%1.xml"_s.arg(i + 1);
}

QString commentsPart(int index)
{
    return u"comments/comment%1.xml"_s.arg(index + 1);
}

QString notesDrawingPart(int index)
{
    return u"drawings/notes%1.vml"_s.arg(index + 1);
}

QString drawingPart(int index)
{
    return u"drawings/drawing%1.xml"_s.arg(index + 1);
}

QString chartPart(int id)
{
    return u"charts/chart%1.xml"_s.arg(id);
}

QString tablePart(int id)
{
    return u"tables/table%1.xml"_s.arg(id);
}

QString threadsPart(int index)
{
    return u"threadedComments/threadedComment%1.xml"_s.arg(index + 1);
}

QString printerPart(int index)
{
    return u"printerSettings/printerSettings%1.bin"_s.arg(index + 1);
}

const auto PeoplePart = u"persons/person.xml"_s;

QByteArray contentTypes(const QList<bool> &notes, const QList<bool> &threads, const QList<bool> &drawings,
                        const QList<bool> &printers, bool pictures, bool theme, int tableCount, int linkCount, int chartCount)
{
    return xmlPart([&](QXmlStreamWriter &xml) {
        xml.writeStartElement(u"Types"_s);
        xml.writeDefaultNamespace(ContentTypesNs);
        for (const auto extension : {u"xml", u"rels"}) {
            xml.writeEmptyElement(u"Default"_s);
            xml.writeAttribute(u"Extension"_s, extension);
            xml.writeAttribute(u"ContentType"_s, QStringView(extension) == u"xml"
                ? u"application/xml" : u"application/vnd.openxmlformats-package.relationships+xml");
        }
        if (notes.contains(true)) {
            xml.writeEmptyElement(u"Default"_s);
            xml.writeAttribute(u"Extension"_s, u"vml");
            xml.writeAttribute(u"ContentType"_s, u"application/vnd.openxmlformats-officedocument.vmlDrawing");
        }
        if (pictures) {
            xml.writeEmptyElement(u"Default"_s);
            xml.writeAttribute(u"Extension"_s, u"png");
            xml.writeAttribute(u"ContentType"_s, u"image/png");
        }
        const auto part = [&](const QString &name, const QString &type) {
            xml.writeEmptyElement(u"Override"_s);
            xml.writeAttribute(u"PartName"_s, u"/xl/"_s + name);
            xml.writeAttribute(u"ContentType"_s, type.contains(u'/') ? type
                : u"application/vnd.openxmlformats-officedocument.spreadsheetml."_s + type);
        };
        part(u"workbook.xml"_s, u"sheet.main+xml"_s);
        part(u"styles.xml"_s, u"styles+xml"_s);
        if (theme)
            part(u"theme/theme1.xml"_s, u"application/vnd.openxmlformats-officedocument.theme+xml"_s);
        for (int i = 0; i < notes.size(); ++i) {
            part(sheetPart(i), u"worksheet+xml"_s);
            if (notes.at(i))
                part(commentsPart(i), u"comments+xml"_s);
            if (threads.at(i))
                part(threadsPart(i), u"application/vnd.ms-excel.threadedcomments+xml"_s);
            if (drawings.at(i))
                part(drawingPart(i), u"application/vnd.openxmlformats-officedocument.drawing+xml"_s);
            if (printers.at(i))
                part(printerPart(i), u"printerSettings"_s);
        }
        if (threads.contains(true))
            part(PeoplePart, u"application/vnd.ms-excel.person+xml"_s);
        for (int id = 1; id <= tableCount; ++id)
            part(tablePart(id), u"table+xml"_s);
        for (int index = 0; index < linkCount; ++index)
            part(workbookLinkPart(index), u"externalLink+xml"_s);
        for (int id = 1; id <= chartCount; ++id)
            part(chartPart(id), u"application/vnd.openxmlformats-officedocument.drawingml.chart+xml"_s);
    });
}

QByteArray writeBook(const Workbook &book)
{
    return xmlPart([&](QXmlStreamWriter &xml) {
        xml.writeStartElement(u"workbook"_s);
        xml.writeDefaultNamespace(SpreadsheetNs);
        xml.writeNamespace(OfficeRelsNs, u"r");
        if (book.date1904) {
            xml.writeEmptyElement(u"workbookPr"_s);
            xml.writeAttribute(u"date1904"_s, u"1");
        }
        xml.writeStartElement(u"bookViews"_s);
        xml.writeEmptyElement(u"workbookView"_s);
        attr(xml, u"activeTab"_s, book.active);
        xml.writeEndElement();
        xml.writeStartElement(u"sheets"_s);
        for (int i = 0; i < book.sheets.size(); ++i) {
            const auto &sheet = book.sheets.at(i);
            xml.writeEmptyElement(u"sheet"_s);
            xml.writeAttribute(u"name"_s, sheet.name);
            attr(xml, u"sheetId"_s, i + 1);
            if (sheet.visibility != Sheet::Visible)
                xml.writeAttribute(u"state"_s, sheet.visibility == Sheet::Hidden ? u"hidden" : u"veryHidden");
            xml.writeAttribute(OfficeRelsNs, u"id"_s, sheetId(i));
        }
        xml.writeEndElement();
        if (!book.links.isEmpty()) {
            xml.writeStartElement(u"externalReferences"_s);
            for (int index = 0; index < book.links.size(); ++index) {
                xml.writeEmptyElement(u"externalReference"_s);
                xml.writeAttribute(OfficeRelsNs, u"id"_s, sheetId(int(book.sheets.size()) + 2 + index));
            }
            xml.writeEndElement();
        }
        if (!book.definedNames.isEmpty() || std::ranges::any_of(book.sheets, [](const Sheet &sheet) {
            return !sheet.print.areas.isEmpty() || !sheet.print.titles.isEmpty();
        })) {
            xml.writeStartElement(u"definedNames"_s);
            for (int i = 0; i < book.sheets.size(); ++i) {
                for (const bool titles : {false, true}) {
                    const auto formula = writePrintRanges(book.sheets.at(i), titles);
                    if (formula.isEmpty())
                        continue;
                    xml.writeStartElement(u"definedName"_s);
                    xml.writeAttribute(u"name"_s, titles ? u"_xlnm.Print_Titles" : u"_xlnm.Print_Area");
                    attr(xml, u"localSheetId"_s, i);
                    xml.writeCharacters(formula);
                    xml.writeEndElement();
                }
            }
            for (const auto &entry : book.definedNames) {
                const int scope = entry.scope.isEmpty() ? -1 : book.sheetIndex(entry.scope);
                if (!entry.scope.isEmpty() && scope < 0)
                    continue;
                auto formula = entry.formula;
                if (entry.name.compare(u"_xlnm._FilterDatabase", Qt::CaseInsensitive) == 0) {
                    if (scope < 0 || !book.sheets.at(scope).filter.range.isValid())
                        continue;
                    const auto &sheet = book.sheets.at(scope);
                    formula = absoluteFormulaRange(sheet.name, sheet.filter.range);
                }
                xml.writeStartElement(u"definedName"_s);
                xml.writeAttribute(u"name"_s, entry.name);
                if (scope >= 0)
                    attr(xml, u"localSheetId"_s, scope);
                if (entry.hidden)
                    xml.writeAttribute(u"hidden"_s, u"1");
                if (!entry.comment.isEmpty())
                    xml.writeAttribute(u"comment"_s, entry.comment);
                xml.writeCharacters(formula);
                xml.writeEndElement();
            }
            xml.writeEndElement();
        }
        xml.writeEmptyElement(u"calcPr"_s);
        xml.writeAttribute(u"calcId"_s, u"0");
        xml.writeAttribute(u"fullCalcOnLoad"_s, u"1");
        if (book.chartTrackingRefBase.has_value()) {
            xml.writeStartElement(u"extLst"_s);
            xml.writeStartElement(u"ext"_s);
            xml.writeAttribute(u"uri"_s, ChartTrackingUri);
            xml.writeNamespace(Excel2013Ns, u"x15");
            xml.writeEmptyElement(Excel2013Ns, u"workbookPr");
            xml.writeAttribute(u"chartTrackingRefBase"_s, *book.chartTrackingRefBase ? u"1" : u"0");
            xml.writeEndElement();
            xml.writeEndElement();
        }
    });
}

void writeCell(QXmlStreamWriter &xml, const Sheet &sheet, Address address, const Cell &cell, const Value &value)
{
    const auto type = value.type;
    const bool formula = !cell.formula.isEmpty();
    xml.writeStartElement(u"c"_s);
    xml.writeAttribute(u"r"_s, address.name());
    if (cell.style || sheet.inheritedStyle(address))
        attr(xml, u"s"_s, cell.style);
    if (type == Value::Text) {
        xml.writeAttribute(u"t"_s, formula ? u"str" : u"inlineStr");
    } else if (type == Value::Boolean) {
        xml.writeAttribute(u"t"_s, u"b");
    } else if (type == Value::Error) {
        xml.writeAttribute(u"t"_s, u"e");
    }
    if (formula)
        xml.writeTextElement(u"f"_s, cell.formula);
    if (type == Value::Text && !formula) {
        xml.writeStartElement(u"is"_s);
        xml.writeStartElement(u"t"_s);
        xml.writeAttribute(u"xml:space"_s, u"preserve");
        xml.writeCharacters(encodeExcelText(value.text));
        xml.writeEndElement();
        xml.writeEndElement();
    } else if (type != Value::Blank) {
        auto text = value.display();
        if (type == Value::Boolean)
            text = value.number ? u"1"_s : u"0"_s;
        else if (type == Value::Number)
            text = QString::number(value.number, 'g', 17);
        else if (type == Value::Text)
            text = encodeExcelText(text);
        else if (text == u"#CIRC!")
            text = u"#VALUE!"_s;
        xml.writeTextElement(u"v"_s, text);
    }
    xml.writeEndElement();
}

QByteArray writeSheet(const Workbook &book, int index, const FormulaResults &results, bool containsNotes,
                      int originalDifferentialCount, int &differentialIndex)
{
    const auto &sheet = book.sheets.at(index);
    return xmlPart([&](QXmlStreamWriter &xml) {
        xml.writeStartElement(u"worksheet"_s);
        xml.writeDefaultNamespace(SpreadsheetNs);
        if (containsNotes || !sheet.tables.isEmpty() || !sheet.pictures.isEmpty() || !sheet.charts.isEmpty()
            || !sheet.print.printerSettings.isEmpty())
            xml.writeNamespace(OfficeRelsNs, u"r");
        if (!sheet.print.pageProperties.isEmpty()) {
            xml.writeStartElement(u"sheetPr"_s);
            writePageAttributeElement(xml, u"pageSetUpPr"_s, sheet.print.pageProperties);
            xml.writeEndElement();
        }
        const auto used = sheet.usedRange();
        if (used.isValid()) {
            xml.writeEmptyElement(u"dimension"_s);
            xml.writeAttribute(u"ref"_s, used.name());
        }
        xml.writeStartElement(u"sheetViews"_s);
        xml.writeStartElement(u"sheetView"_s);
        xml.writeAttribute(u"workbookViewId"_s, u"0");
        xml.writeAttribute(u"showGridLines"_s, sheet.gridLines ? u"1" : u"0");
        if (!sheet.headings)
            xml.writeAttribute(u"showRowColHeaders"_s, u"0");
        if (sheet.showFormulas)
            xml.writeAttribute(u"showFormulas"_s, u"1");
        if (book.active == index)
            xml.writeAttribute(u"tabSelected"_s, u"1");
        attr(xml, u"zoomScale"_s, sheet.zoom);
        if (sheet.freeze.row || sheet.freeze.column) {
            xml.writeEmptyElement(u"pane"_s);
            if (sheet.freeze.row) attr(xml, u"ySplit"_s, sheet.freeze.row);
            if (sheet.freeze.column) attr(xml, u"xSplit"_s, sheet.freeze.column);
            xml.writeAttribute(u"topLeftCell"_s, sheet.freeze.name());
            xml.writeAttribute(u"activePane"_s, sheet.freeze.row && sheet.freeze.column ? u"bottomRight"
                : sheet.freeze.row ? u"bottomLeft" : u"topRight");
            xml.writeAttribute(u"state"_s, u"frozen");
        }
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeEmptyElement(u"sheetFormatPr"_s);
        xml.writeAttribute(u"defaultRowHeight"_s, QString::number(sheet.defaultRowHeight * 0.75));
        xml.writeAttribute(u"defaultColWidth"_s, QString::number((sheet.defaultColumnWidth - 5) / 7.0));

        if (!sheet.columnWidths.isEmpty() || !sheet.hiddenColumns.isEmpty() || !sheet.columnStyles.isEmpty()) {
            xml.writeStartElement(u"cols"_s);
            for (int column = 0; column < MaxColumns; ++column) {
                const bool resized = sheet.columnWidths.contains(column);
                const bool hidden = sheet.hiddenColumns.contains(column);
                const int style = sheet.columnStyles.value(column);
                if (!resized && !hidden && !style)
                    continue;
                xml.writeEmptyElement(u"col"_s);
                attr(xml, u"min"_s, column + 1);
                attr(xml, u"max"_s, column + 1);
                const auto width = sheet.columnWidths.value(column, sheet.defaultColumnWidth);
                xml.writeAttribute(u"width"_s, QString::number(qMax(0.01, (width - 5) / 7.0)));
                if (resized)
                    xml.writeAttribute(u"customWidth"_s, u"1");
                if (hidden)
                    xml.writeAttribute(u"hidden"_s, u"1");
                if (style)
                    attr(xml, u"style"_s, style);
            }
            xml.writeEndElement();
        }
        const auto filtered = filteredRows(sheet, results, index, {}, book.date1904);
        const auto hidden = sheet.hiddenRows | filtered;
        QSet<int> usedRows = hidden;
        for (auto it = sheet.rowHeights.cbegin(); it != sheet.rowHeights.cend(); ++it)
            usedRows.insert(it.key());
        for (auto it = sheet.rowStyles.cbegin(); it != sheet.rowStyles.cend(); ++it)
            usedRows.insert(it.key());
        for (auto it = sheet.cells().cbegin(); it != sheet.cells().cend(); ++it)
            usedRows.insert(Address::fromKey(it.key()).row);
        auto rows = usedRows.values();
        std::sort(rows.begin(), rows.end());

        xml.writeStartElement(u"sheetData"_s);
        auto cell = sheet.cells().cbegin();
        for (const auto row : rows) {
            xml.writeStartElement(u"row"_s);
            attr(xml, u"r"_s, row + 1);
            if (sheet.rowHeights.contains(row)) {
                xml.writeAttribute(u"ht"_s, QString::number(sheet.rowHeights.value(row) * 0.75));
                xml.writeAttribute(u"customHeight"_s, u"1");
            }
            if (hidden.contains(row))
                xml.writeAttribute(u"hidden"_s, u"1");
            if (sheet.rowStyles.contains(row)) {
                attr(xml, u"s"_s, sheet.rowStyles.value(row));
                xml.writeAttribute(u"customFormat"_s, u"1");
            }
            const auto limit = CellKey(row + 1) * MaxColumns;
            for (; cell != sheet.cells().cend() && cell.key() < limit; ++cell) {
                const auto address = Address::fromKey(cell.key());
                writeCell(xml, sheet, address, cell.value(), calculatedValue(cell.value(), results, index, address));
            }
            xml.writeEndElement();
        }
        xml.writeEndElement();
        const bool tableFilter = std::any_of(sheet.tables.cbegin(), sheet.tables.cend(), [&](const StyledTable &table) {
            return table.header && table.range == sheet.filter.range;
        });
        if (!tableFilter)
            writeFilter(xml, sheet.filter);
        if (!sheet.merges().isEmpty()) {
            xml.writeStartElement(u"mergeCells"_s);
            attr(xml, u"count"_s, int(sheet.merges().size()));
            for (const auto &range : sheet.merges()) {
                xml.writeEmptyElement(u"mergeCell"_s);
                xml.writeAttribute(u"ref"_s, range.name());
            }
            xml.writeEndElement();
        }
        writeConditionalFormats(xml, sheet, originalDifferentialCount, differentialIndex);
        writeValidations(xml, sheet.validations);
        writePageAttributeElement(xml, u"printOptions"_s, sheet.print.options);
        if (!sheet.print.margins.isEmpty()) {
            auto margins = sheet.print.margins;
            const std::pair<QStringView, QStringView> defaults[]{{u"left", u"0.7"}, {u"right", u"0.7"},
                {u"top", u"0.75"}, {u"bottom", u"0.75"}, {u"header", u"0.3"}, {u"footer", u"0.3"}};
            for (const auto &[key, value] : defaults) {
                if (!margins.contains(key.toString()))
                    margins.insert(key.toString(), value.toString());
            }
            writePageAttributeElement(xml, u"pageMargins"_s, margins);
        }
        writePageAttributeElement(xml, u"pageSetup"_s, sheet.print.setup, !sheet.print.printerSettings.isEmpty());
        writePrintBreaks(xml, sheet.print.rowBreaks, true);
        writePrintBreaks(xml, sheet.print.columnBreaks, false);
        if (!sheet.pictures.isEmpty() || !sheet.charts.isEmpty()) {
            xml.writeEmptyElement(u"drawing"_s);
            xml.writeAttribute(OfficeRelsNs, u"id"_s, u"sheetDrawing");
        }
        if (containsNotes) {
            xml.writeEmptyElement(u"legacyDrawing"_s);
            xml.writeAttribute(OfficeRelsNs, u"id"_s, u"rId2");
        }
        if (!sheet.tables.isEmpty()) {
            xml.writeStartElement(u"tableParts"_s);
            attr(xml, u"count"_s, int(sheet.tables.size()));
            for (int i = 0; i < sheet.tables.size(); ++i) {
                xml.writeEmptyElement(u"tablePart"_s);
                xml.writeAttribute(OfficeRelsNs, u"id"_s, sheetId(i + 2));
            }
            xml.writeEndElement();
        }
        const auto manualFiltered = sheet.hiddenRows & filtered;
        if (!manualFiltered.isEmpty()) {
            xml.writeStartElement(u"extLst"_s);
            xml.writeStartElement(u"ext"_s);
            xml.writeAttribute(u"uri"_s, ManualVisibilityNs);
            xml.writeStartElement(u"manualHiddenRows"_s);
            xml.writeDefaultNamespace(ManualVisibilityNs);
            auto rows = manualFiltered.values();
            std::sort(rows.begin(), rows.end());
            QStringList indices;
            for (const int row : rows)
                indices.append(QString::number(row + 1));
            xml.writeCharacters(indices.join(u' '));
            xml.writeEndElement();
            xml.writeEndElement();
            xml.writeEndElement();
        }
    });
}

}

bool readXlsx(const QString &path, Workbook &book, QString &error, WorkbookReadProgress *progress,
              XlsxSource *source, FormulaResults *evaluated)
{
    ZipPackage parts;
    const auto stop = progress ? progress->stop.get_token() : std::stop_token{};
    if (!readZip(path, parts, error, progress) || stop.stop_requested())
        return false;
    return xlsx::decodePackage(std::move(parts), path, book, error, progress, source, evaluated);
}

bool xlsx::decodePackage(ZipPackage parts, const QString &path, Workbook &book, QString &error,
                         WorkbookReadProgress *progress, XlsxSource *source, FormulaResults *evaluated)
{
    const auto stop = progress ? progress->stop.get_token() : std::stop_token{};
    if (progress)
        progress->begin(WorkbookReadStage::ParseWorkbook);
    const auto main = partOfType(relationships(parts), u"officeDocument");
    if (main.isEmpty()) {
        error = uiText(u"未找到 XLSX 工作簿部件。");
        return false;
    }
    Workbook result;
    result.filePath = QFileInfo(path).absoluteFilePath();
    QList<SheetPart> sheets;
    QStringList linkIds;
    if (!readBook(parts.value(main), result, sheets, linkIds, error))
        return false;
    const auto rels = relationships(parts, main);
    for (const auto &id : linkIds) {
        const auto rel = rels.value(id);
        WorkbookLink link;
        if (rel.type != u"externalLink" || !readWorkbookLink(parts.value(rel.part), parts.value(siblingRelationships(rel.part)),
                                                             result.filePath, link)) {
            error = uiText(u"XLSX 工作簿链接部件损坏或缺失。");
            return false;
        }
        result.links.append(std::move(link));
    }
    result.commentPeople = parts.value(partOfType(rels, u"person"));
    QList<CellStyle> differential;
    if (!readStyles(parts.value(partOfType(rels, u"styles")), parts.value(partOfType(rels, u"theme")), result, differential, error))
        return false;
    const auto sharedStrings = partOfType(rels, u"sharedStrings");
    QList<QString> strings;
    if (!sharedStrings.isEmpty() && !readSharedStrings(parts.value(sharedStrings), strings, result, error, stop))
        return false;
    const int originalActive = std::exchange(result.active, -1);
    QList<QSet<int>> manualFiltered;
    QStringList worksheetParts;
    bool hasActiveFilters = false;
    qint64 remainingPicturePixels = MaxWorkbookPicturePixels;
    qsizetype totalXmlBytes = 0;
    qsizetype parsedXmlBytes = 0;
    if (progress) {
        for (const auto &part : sheets) {
            const auto rel = rels.value(part.id);
            if (rel.type == u"worksheet")
                totalXmlBytes += parts.value(rel.part).size();
        }
        progress->report(0, totalXmlBytes);
    }
    for (int index = 0; index < sheets.size(); ++index) {
        if (stop.stop_requested())
            return false;
        const auto &part = sheets.at(index);
        const auto rel = rels.value(part.id);
        if (rel.type != u"worksheet") {
            if (rel.type == u"chartsheet" || rel.type == u"dialogsheet") {
                result.compatibility.insert(uiText(u"独立图表或对话框工作表"));
                continue;
            }
            error = uiText(u"找不到工作表“%1”的数据。").arg(part.name);
            return false;
        }
        Sheet sheet(part.name);
        sheet.visibility = part.visibility;
        sheet.print = part.print;
        const auto sheetRels = relationships(parts, rel.part);
        const auto comments = partOfType(sheetRels, u"comments");
        const bool knownDrawing = !comments.isEmpty() && isNoteDrawing(parts.value(partOfType(sheetRels, u"vmlDrawing")));
        bool knownTables = false;
        AutoFilter tableFilter;
        for (const auto &relationship : sheetRels) {
            if (relationship.type != u"table")
                continue;
            knownTables = true;
            StyledTable table;
            AutoFilter filter;
            if (!readTable(parts.value(relationship.part), table, filter))
                result.compatibility.insert(uiText(u"高级表格设置"));
            if (table.range.isValid() && !table.name.isEmpty()) {
                sheet.tables.append(std::move(table));
                if (filter.range.isValid()) {
                    if (tableFilter.range.isValid())
                        result.compatibility.insert(uiText(u"同一工作表中的多个表格筛选"));
                    else
                        tableFilter = std::move(filter);
                }
            }
        }
        QSet<int> manual;
        QString drawingId;
        QString printerId;
        const auto xml = parts.value(rel.part);
        if (!WorksheetReader(xml, result, sheet, strings, differential, knownDrawing, knownTables,
                             manual, drawingId, printerId, stop, progress, parsedXmlBytes, totalXmlBytes).read(error))
            return false;
        parsedXmlBytes += xml.size();
        if (progress)
            progress->report(parsedXmlBytes, totalXmlBytes);
        if (!printerId.isEmpty()) {
            const auto printer = sheetRels.value(printerId);
            if (printer.type == u"printerSettings")
                sheet.print.printerSettings = parts.value(printer.part);
            if (sheet.print.printerSettings.isEmpty())
                result.compatibility.insert(uiText(AdvancedPrinting));
        }
        if (!drawingId.isEmpty()) {
            const auto drawing = sheetRels.value(drawingId);
            const auto drawingRels = relationships(parts, drawing.part);
            const auto related = [&](QString id, QStringView type) -> QByteArray {
                const auto part = drawingRels.value(id);
                return part.type == type ? parts.value(part.part) : QByteArray{};
            };
            if (drawing.type != u"drawing" || !readDrawings(parts.value(drawing.part),
                [&](QString id) { return related(id, u"image"); }, [&](QString id) { return related(id, u"chart"); }, sheet, remainingPicturePixels))
                result.compatibility.insert(uiText(u"图表、图片、批注、表格对象或控件"));
        }
        if (!comments.isEmpty() && !readNotes(parts.value(comments), sheet))
            result.compatibility.insert(uiText(u"无法读取的注释"));
        auto threads = partOfType(sheetRels, u"threadedComment");
        if (threads.isEmpty())
            threads = partOfType(sheetRels, u"threadedComments");
        if (!threads.isEmpty() && !readThreads(parts.value(threads), sheet))
            result.compatibility.insert(uiText(u"部分线程批注"));
        if (tableFilter.range.isValid()) {
            if (!sheet.filter.range.isValid())
                sheet.filter = std::move(tableFilter);
            else
                result.compatibility.insert(uiText(u"同一工作表中的多个筛选区域"));
        }
        hasActiveFilters |= sheet.filter.isActive();
        manualFiltered.append(std::move(manual));
        if (source)
            worksheetParts.append(rel.part);
        if (index == originalActive)
            result.active = int(result.sheets.size());
        result.sheets.append(std::move(sheet));
    }
    for (auto part = parts.cbegin(); part != parts.cend(); ++part) {
        if (part.key().contains(u"vbaProject") || part.key().startsWith(u"_xmlsignatures/")
            || part.key().contains(u"connections") || part.key().contains(u"customXml/"))
            result.compatibility.insert(uiText(u"宏、数字签名、连接或自定义数据"));
    }
    if (result.sheets.isEmpty()) {
        error = uiText(u"没有可显示的单元格工作表。");
        return false;
    }
    if (result.definedNames.removeIf([&](const DefinedName &entry) {
            return !entry.scope.isEmpty() && result.sheetIndex(entry.scope) < 0;
        })) {
        result.compatibility.insert(uiText(u"定义名称"));
    }
    if (!result.ensureVisibleActiveSheet()) {
        error = uiText(u"工作簿没有可见工作表。");
        return false;
    }
    FormulaResults values;
    if (hasActiveFilters || evaluated)
        values = calculate(result, stop, progress);
    if (stop.stop_requested())
        return false;
    if (hasActiveFilters) {
        if (progress)
            progress->begin(WorkbookReadStage::PrepareView);
        for (int index = 0; index < result.sheets.size(); ++index) {
            auto &sheet = result.sheets[index];
            sheet.hiddenRows -= filteredRows(sheet, values, index, stop, result.date1904);
            sheet.hiddenRows |= manualFiltered.at(index);
            if (stop.stop_requested())
                return false;
        }
    }
    if (evaluated)
        *evaluated = std::move(values);
    if (source)
        *source = {std::move(parts), main, sharedStrings, std::move(worksheetParts), result};
    book = std::move(result);
    return true;
}

bool xlsx::encodePackage(const QString &path, const Workbook &book, const FormulaResults &results,
                         ZipPackage &parts, QString &error)
{
    if (book.protectedDocument || book.sheets.isEmpty() || book.styles.isEmpty()) {
        error = uiText(u"当前工作簿无法写入。");
        return false;
    }
    QList<bool> notes;
    QList<bool> threads;
    QList<bool> drawings;
    QList<bool> printers;
    bool pictures = false;
    int tableCount = 0;
    int chartCount = 0;
    for (const auto &sheet : book.sheets) {
        notes.append(hasNotes(sheet));
        threads.append(hasThreads(sheet));
        drawings.append(!sheet.pictures.isEmpty() || !sheet.charts.isEmpty());
        printers.append(!sheet.print.printerSettings.isEmpty());
        pictures |= !sheet.pictures.isEmpty();
        tableCount += int(sheet.tables.size());
        chartCount += int(sheet.charts.size());
    }
    const bool theme = !book.originalTheme.isEmpty();
    parts.insert(u"[Content_Types].xml"_s,
        contentTypes(notes, threads, drawings, printers, pictures, theme, tableCount, int(book.links.size()), chartCount));
    parts.insert(u"_rels/.rels"_s, xmlPart([](QXmlStreamWriter &xml) {
        xml.writeStartElement(u"Relationships"_s);
        xml.writeDefaultNamespace(PackageRelsNs);
        relationship(xml, u"rId1"_s, u"officeDocument"_s, u"xl/workbook.xml"_s);
    }));
    parts.insert(u"xl/workbook.xml"_s, writeBook(book));
    parts.insert(u"xl/_rels/workbook.xml.rels"_s, xmlPart([&](QXmlStreamWriter &xml) {
        xml.writeStartElement(u"Relationships"_s);
        xml.writeDefaultNamespace(PackageRelsNs);
        for (int i = 0; i < book.sheets.size(); ++i)
            relationship(xml, sheetId(i), u"worksheet"_s, sheetPart(i));
        relationship(xml, sheetId(int(book.sheets.size())), u"styles"_s, u"styles.xml"_s);
        if (theme)
            relationship(xml, u"workbookTheme"_s, u"theme"_s, u"theme/theme1.xml"_s);
        if (threads.contains(true))
            relationship(xml, sheetId(int(book.sheets.size() + 1)), QString(PersonRelationship), PeoplePart);
        for (int index = 0; index < book.links.size(); ++index)
            relationship(xml, sheetId(int(book.sheets.size()) + 2 + index), u"externalLink"_s, workbookLinkPart(index));
    }));
    writeWorkbookLinks(parts, book, path);
    if (threads.contains(true))
        parts.insert(u"xl/"_s + PeoplePart, writePeople(book));
    if (theme)
        parts.insert(u"xl/theme/theme1.xml"_s, book.originalTheme);
    int originalDifferentialCount = 0;
    auto styles = writeStyles(book, originalDifferentialCount, error);
    if (styles.isEmpty())
        return false;
    parts.insert(u"xl/styles.xml"_s, std::move(styles));
    int differentialIndex = originalDifferentialCount;
    int tableId = 1;
    int imageId = 1;
    int chartId = 1;
    for (int i = 0; i < book.sheets.size(); ++i) {
        const auto sheet = u"xl/"_s + sheetPart(i);
        const auto &model = book.sheets.at(i);
        const bool containsNotes = notes.at(i);
        const bool containsDrawings = drawings.at(i);
        const bool containsPrinter = printers.at(i);
        parts.insert(sheet, writeSheet(book, i, results, containsNotes, originalDifferentialCount, differentialIndex));
        if (containsNotes) {
            parts.insert(u"xl/"_s + commentsPart(i), writeNotes(model));
            parts.insert(u"xl/"_s + notesDrawingPart(i), writeNoteDrawing(model));
        }
        if (threads.at(i))
            parts.insert(u"xl/"_s + threadsPart(i), writeThreads(model));
        if (containsDrawings) {
            const auto drawing = u"xl/"_s + drawingPart(i);
            QStringList media;
            for (const auto &picture : model.pictures) {
                const auto part = u"media/image%1.png"_s.arg(imageId++);
                QByteArray png;
                QBuffer buffer(&png);
                buffer.open(QIODevice::WriteOnly);
                if (!picture.image.save(&buffer, "PNG")) {
                    error = uiText(u"无法保存图片“%1”。").arg(picture.name);
                    return false;
                }
                media.append(part);
                parts.insert(u"xl/"_s + part, std::move(png));
            }
            QStringList charts;
            for (const auto &chart : model.charts) {
                const auto part = chartPart(chartId++);
                parts.insert(u"xl/"_s + part, writeChart(book, results, i, chart));
                charts.append(part);
            }
            parts.insert(drawing, writeDrawings(model));
            parts.insert(siblingRelationships(drawing), xmlPart([&](QXmlStreamWriter &xml) {
                xml.writeStartElement(u"Relationships"_s);
                xml.writeDefaultNamespace(PackageRelsNs);
                for (int j = 0; j < media.size(); ++j)
                    relationship(xml, sheetId(j), u"image"_s, u"../"_s + media.at(j));
                for (int j = 0; j < charts.size(); ++j)
                    relationship(xml, sheetId(int(media.size()) + j), u"chart"_s, u"../"_s + charts.at(j));
            }));
        }
        if (containsPrinter)
            parts.insert(u"xl/"_s + printerPart(i), model.print.printerSettings);
        if (containsNotes || threads.at(i) || !model.tables.isEmpty() || containsDrawings || containsPrinter) {
            parts.insert(siblingRelationships(sheet), xmlPart([&](QXmlStreamWriter &xml) {
                xml.writeStartElement(u"Relationships"_s);
                xml.writeDefaultNamespace(PackageRelsNs);
                if (containsNotes) {
                    relationship(xml, u"rId1"_s, u"comments"_s, u"../"_s + commentsPart(i));
                    relationship(xml, u"rId2"_s, u"vmlDrawing"_s, u"../"_s + notesDrawingPart(i));
                }
                if (threads.at(i))
                    relationship(xml, sheetId(int(model.tables.size() + 2)), QString(ThreadRelationship), u"../"_s + threadsPart(i));
                if (containsDrawings)
                    relationship(xml, u"sheetDrawing"_s, u"drawing"_s, u"../"_s + drawingPart(i));
                if (containsPrinter)
                    relationship(xml, QString(PrinterRelationshipId), u"printerSettings"_s, u"../"_s + printerPart(i));
                for (int table = 0; table < model.tables.size(); ++table)
                    relationship(xml, sheetId(table + 2), u"table"_s, u"../"_s + tablePart(tableId + table));
            }));
        }
        for (const auto &table : model.tables) {
            parts.insert(u"xl/"_s + tablePart(tableId), writeTable(model, table, tableId));
            ++tableId;
        }
    }
    return true;
}

bool writeXlsx(const QString &path, const Workbook &book, const FormulaResults &results, QString &error, XlsxSource *source)
{
    ZipPackage parts;
    if (!xlsx::encodePackage(path, book, results, parts, error) || !writeZip(path, parts, error))
        return false;
    if (source) {
        QStringList worksheets;
        for (int i = 0; i < book.sheets.size(); ++i)
            worksheets.append(u"xl/"_s + sheetPart(i));
        *source = {std::move(parts), u"xl/workbook.xml"_s, {}, std::move(worksheets), book};
    }
    return true;
}

}
