#include "io/xls/XlsFile.h"
#include "formula/References.h"
#include "io/xls/XlsCompoundFile.h"
#include "io/xls/XlsFormula.h"
#include "io/xls/XlsRecords.h"
#include "io/xls/XlsStyles.h"
#include "ui/UiLanguage.h"

#include <QFileInfo>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

using namespace xls;
constexpr qint64 XlsBytesLimit = 128 * 1024 * 1024;
constexpr int XlsCellLimit = 2'000'000;

struct SheetEntry
{
    quint32 offset;
    quint8 kind;
    QString name;
    Sheet::Visibility visibility;
};

Range recordRange(const BinaryView &data, qsizetype offset)
{
    const Range range{{data.word(offset), data.word(offset + 4)}, {data.word(offset + 2), data.word(offset + 6)}};
    if (!range.isValid() || range.last.column >= BiffColumns)
        throw InvalidRecord{};
    return range;
}

double rkNumber(quint32 bits)
{
    const auto value = bits & 2 ? double(std::bit_cast<qint32>(bits) >> 2)
                                : std::bit_cast<double>(quint64(bits & ~3u) << 32);
    return bits & 1 ? value / 100 : value;
}

QList<DataValidation> readValidation(const BinaryView &data, const QStringList &references)
{
    constexpr std::array<QStringView, 8> kinds{u"none",u"whole",u"decimal",u"list",u"date",u"time",u"textLength",u"custom"};
    constexpr std::array<QStringView, 8> operations{u"between",u"notBetween",u"equal",u"notEqual",u"greaterThan",
                                                  u"lessThan",u"greaterThanOrEqual",u"lessThanOrEqual"};
    constexpr std::array<QStringView, 3> errors{u"stop",u"warning",u"information"};
    const auto flags = data.dword(0);
    const auto kind = flags & 15;
    const auto operation = (flags >> 20) & 15;
    const auto alert = (flags >> 4) & 7;
    if (kind >= kinds.size() || kinds[kind] == u"time" || operation >= operations.size() || alert >= errors.size())
        return {};
    DataValidation validation;
    validation.type = kinds[kind].toString();
    validation.operation = operations[operation].toString();
    validation.errorStyle = errors[alert].toString();
    validation.allowBlank = flags & 0x100;
    validation.dropdown = !(flags & 0x200);
    validation.showPrompt = flags & 0x40000;
    validation.showError = flags & 0x80000;
    qsizetype pos = 4;
    const auto readText = [&] {
        const auto length = data.word(pos);
        pos += 2;
        return data.string(pos, length).remove(QChar::Null);
    };
    validation.promptTitle = readText();
    validation.errorTitle = readText();
    validation.prompt = readText();
    validation.error = readText();
    const auto tokens = [&] {
        const auto length = data.word(pos);
        const auto result = data.slice(pos + 4, length);
        pos += 4 + length;
        return result;
    };
    const auto first = tokens();
    const auto second = tokens();
    const auto count = data.word(pos);
    pos += 2;
    if (!count)
        return {};
    const auto anchor = recordRange(data, pos).first;
    if (validation.type == u"list" && (flags & 0x80)) {
        const BinaryView literal(first);
        if (literal.byte(0) != 0x17)
            return {};
        qsizetype start = 2;
        auto text = literal.string(start, literal.byte(1));
        if (text.contains(u','))
            return {};
        validation.first = u'"' + text.replace(QChar::Null, u',').replace(u"\""_s, u"\"\""_s) + u'"';
    } else if (!first.isEmpty()) {
        validation.first = decodeFormula(first, anchor, references);
        if (validation.first.isEmpty())
            return {};
    }
    if (!second.isEmpty() && validation.type != u"list") {
        validation.second = decodeFormula(second, anchor, references);
        if (validation.second.isEmpty())
            return {};
    }
    QList<DataValidation> result;
    for (int i = 0; i < count; ++i) {
        auto rule = validation;
        rule.range = recordRange(data, pos + i * 8);
        const auto offset = [&](const QString &formula) {
            return shiftFormula(formula, rule.range.first.row - anchor.row, rule.range.first.column - anchor.column);
        };
        rule.first = offset(rule.first);
        rule.second = offset(rule.second);
        result.append(std::move(rule));
    }
    return result;
}

class WorksheetReader
{
public:
    WorksheetReader(const Records &records, Workbook &book, Sheet &sheet, Styles &styles,
                    const QStringList &strings, const QStringList &references, int &cellCount)
        : m_records(records), m_book(book), m_sheet(sheet), m_styles(styles), m_strings(strings),
          m_references(references), m_cellCount(cellCount) {}

    void read(qsizetype offset, qsizetype limit, WorkbookReadProgress *progress, qsizetype completed)
    {
        const auto bop = m_records.at(offset);
        if (bop.id != Bof || bop.data.word(0) != 0x0600 || bop.data.word(2) != 0x0010)
            throw InvalidRecord{};
        int depth = 0;
        qsizetype checkpoint = bop.end;
        for (auto next = bop.end; next < limit;) {
            if (progress && next >= checkpoint) {
                progress->report(completed + next - offset, m_records.size());
                checkpoint = next + 64 * 1024;
            }
            const auto record = m_records.at(next);
            next = record.end;
            if (next > limit)
                throw InvalidRecord{};
            if (record.id == Bof) {
                if (!depth && record.data.word(2) == 0x0020)
                    warn(u"旧版图表和绘图对象");
                ++depth;
            } else if (record.id == Eof) {
                if (!depth) {
                    finish();
                    return;
                }
                --depth;
            } else if (!depth) {
                next = readRecord(record, limit);
            }
        }
        throw InvalidRecord{};
    }

private:
    struct FormulaCell { Address address; int style; QByteArrayView tokens; Value cached; };
    struct Note { Address address; quint16 id; QString author; };

    void warn(QStringView feature) { m_book.compatibility.insert(uiText(feature)); }

    Address addressAt(const BinaryView &data) const
    {
        const Address address{data.word(0), data.word(2)};
        if (address.column >= BiffColumns)
            throw InvalidRecord{};
        return address;
    }

    void setCell(Address address, int style, Value value, QString formula = {})
    {
        if (++m_cellCount > XlsCellLimit)
            throw InvalidRecord{};
        if (value.type == Value::Number && !std::isfinite(value.number))
            throw InvalidRecord{};
        Cell cell;
        cell.style = m_styles.cell(style, m_book);
        if (formula.isEmpty())
            cell.value = std::move(value);
        else {
            cell.formula = std::move(formula);
            cell.savedResult = std::move(value);
        }
        m_sheet.setCell(address, std::move(cell));
    }

    void readFormula(const BinaryView &data)
    {
        const auto address = addressAt(data);
        const auto tokens = data.slice(22, data.word(20));
        const bool special = data.word(12) == 0xffff;
        const auto kind = data.byte(6);
        const auto value = data.byte(8);
        Value cached;
        if (!special)
            cached = Value::numeric(data.number(6));
        else if (kind == 1)
            cached = Value::boolean(value != 0);
        else if (kind == 2)
            cached = Value::error(biffError(value));
        m_formulas.append({address, data.word(4), tokens, cached});
        if (m_formulas.size() + m_cellCount > XlsCellLimit)
            throw InvalidRecord{};
        m_pendingFormulaString = special && kind == 0;
    }

    void readMany(const BinaryView &data, bool numeric)
    {
        const auto address = addressAt(data);
        const auto end = data.word(data.size() - 2);
        const int width = numeric ? 6 : 2;
        if (end < address.column || end >= BiffColumns || data.size() != 6 + (end - address.column + 1) * width)
            throw InvalidRecord{};
        for (int column = address.column; column <= end; ++column) {
            const auto offset = 4 + (column - address.column) * width;
            setCell({address.row, column}, data.word(offset),
                    numeric ? Value::numeric(rkNumber(data.dword(offset + 2))) : Value{});
        }
    }

    void readRow(const BinaryView &data)
    {
        const auto row = data.word(0);
        const auto flags = data.dword(12);
        const auto height = data.word(6) & 0x7fff;
        if ((flags & 0x60 || height != 300) && height)
            m_sheet.rowHeights.insert(row, qBound(1, qRound(height / 15.0), 546));
        if (flags & 0x20)
            m_sheet.hiddenRows.insert(row);
        if (flags & 0x80)
            m_sheet.rowStyles.insert(row, m_styles.cell((flags >> 16) & 0xfff, m_book));
        if (flags & 0x17)
            warn(u"行列分组");
    }

    void readColumns(const BinaryView &data)
    {
        const auto first = data.word(0);
        const auto last = qMin(int(data.word(2)), BiffColumns - 1);
        if (first > last)
            return;
        const auto width = qBound(1, qRound(data.word(4) * 7.0 / 256), 1790);
        const auto style = m_styles.cell(data.word(6), m_book);
        const auto flags = data.word(8);
        for (int column = first; column <= last; ++column) {
            m_sheet.columnWidths.insert(column, width);
            if (style)
                m_sheet.columnStyles.insert(column, style);
            if (flags & 1)
                m_sheet.hiddenColumns.insert(column);
        }
        if (flags & 0x1700)
            warn(u"行列分组");
    }

    void readNoteText(const QList<Record> &blocks)
    {
        if (!m_noteObject)
            return;
        auto remaining = qsizetype(blocks.first().data.word(10));
        if (remaining > MaxCellText)
            throw InvalidRecord{};
        QString text;
        for (qsizetype i = 1; i < blocks.size() && remaining; ++i) {
            const auto &block = blocks.at(i).data;
            const bool wide = block.byte(0) & 1;
            const auto width = wide ? 2 : 1;
            const auto count = (block.size() - 1) / width;
            if ((block.size() - 1) % width || !count || count > remaining)
                break;
            text += block.characters(1, count, wide);
            remaining -= count;
        }
        if (!remaining)
            m_noteTexts.insert(*m_noteObject, std::move(text));
        else
            warn(u"部分旧版批注");
        m_noteObject.reset();
    }

    qsizetype readRecord(const Record &record, qsizetype limit)
    {
        const auto &data = record.data;
        switch (record.id) {
        case 0x002f: throw InvalidRecord{}; // FilePass is never interpreted.
        case 0x0012: m_book.protectedDocument |= data.word(0) != 0; break;
        case 0x0208: readRow(data); break;
        case 0x007d: readColumns(data); break;
        case 0x00e5: {
            const auto count = data.word(0);
            if (m_sheet.merges().size() + count > 20'000)
                throw InvalidRecord{};
            for (int i = 0; i < count; ++i) {
                const auto range = recordRange(data, 2 + i * 8);
                if (range.size() > 1 && !m_sheet.addMerge(range))
                    throw InvalidRecord{};
            }
            break;
        }
        case 0x00fd: {
            const auto index = data.dword(6);
            if (index >= m_strings.size())
                throw InvalidRecord{};
            setCell(addressAt(data), data.word(4), Value::string(m_strings.at(index)));
            break;
        }
        case 0x0204:
        case 0x00d6: {
            const auto blocks = m_records.continued(record, limit);
            // RString and Label share the same initial Unicode string structure.
            if (record.id == 0x00d6)
                warn(u"单元格富文本");
            setCell(addressAt(data), data.word(4), Value::string(continuedString(blocks, 6)));
            return blocks.last().end;
        }
        case 0x0203: setCell(addressAt(data), data.word(4), Value::numeric(data.number(6))); break;
        case 0x027e: setCell(addressAt(data), data.word(4), Value::numeric(rkNumber(data.dword(6)))); break;
        case 0x0201: setCell(addressAt(data), data.word(4), {}); break;
        case 0x0205: setCell(addressAt(data), data.word(4), data.byte(7) ? Value::error(biffError(data.byte(6)))
                                                                       : Value::boolean(data.byte(6) != 0)); break;
        case 0x00bd: readMany(data, true); break;
        case 0x00be: readMany(data, false); break;
        case 0x0006: readFormula(data); break;
        case 0x0207: {
            const auto blocks = m_records.continued(record, limit);
            if (m_pendingFormulaString && !m_formulas.isEmpty())
                m_formulas.last().cached = Value::string(continuedString(blocks));
            m_pendingFormulaString = false;
            return blocks.last().end;
        }
        case 0x04bc: {
            const Address start{data.word(0), data.byte(4)};
            m_shared.insert(start.key(), data.slice(10, data.word(8)));
            break;
        }
        case 0x023e: {
            const auto flags = data.word(0);
            m_frozen = flags & 8;
            m_sheet.gridLines = flags & 2;
            m_sheet.headings = flags & 4;
            m_sheet.showFormulas = flags & 1;
            break;
        }
        case 0x0041: m_freeze = {data.word(2), data.word(0)}; break;
        case 0x002a: m_sheet.print.options.insert(u"headings"_s, data.word(0) ? u"1"_s : u"0"_s); break;
        case 0x002b: m_sheet.print.options.insert(u"gridLines"_s, data.word(0) ? u"1"_s : u"0"_s); break;
        case 0x0026: case 0x0027: case 0x0028: case 0x0029: {
            constexpr std::array<QStringView, 4> margins{u"left",u"right",u"top",u"bottom"};
            const auto margin = data.number(0);
            if (std::isfinite(margin) && margin >= 0)
                m_sheet.print.margins.insert(margins[record.id - 0x0026].toString(), QString::number(margin, 'g', 10));
            break;
        }
        case 0x0081:
            if (data.word(0) & 0x0100)
                m_sheet.print.pageProperties.insert(u"fitToPage"_s, u"1"_s);
            break;
        case 0x00a1: {
            const auto flags = data.word(10);
            if (!(flags & 4)) {
                if (!(flags & 0x40))
                    m_sheet.print.setup.insert(u"orientation"_s, (flags & 2) ? u"portrait"_s : u"landscape"_s);
                if (data.word(0)) m_sheet.print.setup.insert(u"paperSize"_s, QString::number(data.word(0)));
                if (data.word(2)) m_sheet.print.setup.insert(u"scale"_s, QString::number(data.word(2)));
            }
            if (m_sheet.print.pageProperties.contains(u"fitToPage"_s)) {
                m_sheet.print.setup.insert(u"fitToWidth"_s, QString::number(data.word(6)));
                m_sheet.print.setup.insert(u"fitToHeight"_s, QString::number(data.word(8)));
            }
            break;
        }
        case 0x005d: {
            const auto type = data.size() >= 8 && data.word(0) == 0x15 ? data.word(4) : 0;
            if (type == 0x19)
                m_noteObject = data.word(6);
            else {
                m_noteObject.reset();
                warn(u"旧版图表和绘图对象");
            }
            break;
        }
        case 0x01b6: {
            const auto blocks = m_records.continued(record, limit);
            try { readNoteText(blocks); }
            catch (const InvalidRecord &) { warn(u"部分旧版批注"); }
            return blocks.last().end;
        }
        case 0x001c: {
            try {
                qsizetype start = 10;
                m_notes.append({addressAt(data), data.word(6), data.string(start, data.word(8))});
            } catch (const InvalidRecord &) {
                warn(u"部分旧版批注");
            }
            break;
        }
        case 0x01be: {
            try {
                const auto rules = readValidation(data, m_references);
                if (rules.isEmpty() || m_sheet.validations.size() + rules.size() > 20'000)
                    warn(u"数据验证规则");
                else
                    m_sheet.validations += rules;
            } catch (const InvalidRecord &) {
                warn(u"数据验证规则");
            }
            break;
        }
        case 0x0014: case 0x0015: case 0x001a: case 0x001b: warn(u"部分打印设置"); break;
        case 0x01b0: warn(u"高级条件格式"); break;
        case 0x009d: case 0x009e: warn(u"高级筛选或排序设置"); break;
        case 0x00b0: warn(u"名称、数据透视表或工作簿扩展"); break;
        case 0x01b8: warn(u"单元格超链接"); break;
        case 0x0221: case 0x0236: warn(u"数组公式或模拟运算表"); break;
        }
        return record.end;
    }

    void finish()
    {
        for (const auto &cell : m_formulas) {
            m_records.checkpoint();
            auto tokens = cell.tokens;
            const BinaryView data(tokens);
            if (data.size() == 5 && data.byte(0) == 1) {
                const Address origin{data.word(1), data.word(3)};
                tokens = origin.column < BiffColumns ? m_shared.value(origin.key()) : QByteArrayView{};
            }
            const auto formula = decodeFormula(tokens, cell.address, m_references);
            if (formula.isEmpty())
                warn(u"部分旧版公式仅保留计算结果");
            setCell(cell.address, cell.style, cell.cached, formula);
        }
        for (const auto &note : m_notes) {
            if (!m_noteTexts.contains(note.id)) {
                warn(u"部分旧版批注");
                continue;
            }
            auto cell = m_sheet.cell(note.address);
            cell.note = m_noteTexts.value(note.id);
            cell.noteAuthor = note.author;
            m_sheet.setCell(note.address, std::move(cell));
        }
        if (m_frozen && m_freeze.isValid() && m_freeze.column < BiffColumns)
            m_sheet.freeze = m_freeze;
    }

    const Records &m_records;
    Workbook &m_book;
    Sheet &m_sheet;
    Styles &m_styles;
    const QStringList &m_strings;
    const QStringList &m_references;
    int &m_cellCount;
    QList<FormulaCell> m_formulas;
    QHash<CellKey, QByteArrayView> m_shared;
    QList<Note> m_notes;
    QHash<quint16, QString> m_noteTexts;
    std::optional<quint16> m_noteObject;
    bool m_pendingFormulaString = false;
    bool m_frozen = false;
    Address m_freeze;
};

bool readBiff(const Records &records, Workbook &book, QString &error, WorkbookReadProgress *progress)
{
    const auto root = records.at(0);
    if (root.id != Bof || root.data.word(0) != 0x0600 || root.data.word(2) != 5) {
        error = uiText(u"请选择 Excel 97–2003（BIFF8）格式的 XLS 工作簿。");
        return false;
    }
    Styles styles;
    QList<SheetEntry> sources;
    QList<bool> internalBooks;
    struct Reference { int book; int first; int last; };
    QList<Reference> references;
    QStringList strings;
    int active = 0;
    qsizetype globalEnd = 0;
    bool rich = false;
    for (auto offset = root.end; offset < records.size();) {
        const auto record = records.at(offset);
        offset = record.end;
        const auto &data = record.data;
        if (record.id == Eof) {
            globalEnd = offset;
            break;
        }
        switch (record.id) {
        case 0x002f:
            error = uiText(u"此 XLS 工作簿已加密，无法打开。");
            return false;
        case 0x0085: {
            const auto state = data.byte(4) & 3;
            qsizetype start = 7;
            const auto visibility = state == 2 ? Sheet::VeryHidden : state == 1 ? Sheet::Hidden : Sheet::Visible;
            sources.append({data.dword(0), data.byte(5), data.string(start, data.byte(6)), visibility});
            if (sources.size() > 1024)
                throw InvalidRecord{};
            break;
        }
        case 0x003d: active = data.word(10); break;
        case 0x0022: book.date1904 = data.word(0) == 1; break;
        case 0x0012: book.protectedDocument |= data.word(0) != 0; break;
        case 0x005b: book.protectedDocument |= data.word(2) != 0; break;
        case 0x00fc: {
            const auto blocks = records.continued(record, records.size());
            strings = sharedStrings(blocks, records, rich);
            offset = blocks.last().end;
            break;
        }
        case 0x01ae: internalBooks.append(data.word(2) == 0x0401); break;
        case 0x0017: {
            const auto count = data.word(0);
            for (int i = 0; i < count; ++i) {
                const auto start = 2 + 6 * i;
                references.append({data.word(start), data.word(start + 2), data.word(start + 4)});
            }
            break;
        }
        case 0x0018: book.compatibility.insert(uiText(u"名称、数据透视表或工作簿扩展")); break;
        case 0x00d3: book.compatibility.insert(uiText(u"宏、数字签名、连接或自定义数据")); break;
        default: styles.read(record); break;
        }
    }
    if (!globalEnd || sources.isEmpty())
        throw InvalidRecord{};
    if (rich)
        book.compatibility.insert(uiText(u"单元格富文本"));
    if (std::ranges::any_of(internalBooks, [](bool internal) { return !internal; }))
        book.compatibility.insert(uiText(u"旧版外部工作簿链接"));
    QStringList referenceSheets;
    for (const auto &reference : references) {
        referenceSheets.append(internalBooks.value(reference.book) && reference.first == reference.last
            && reference.first < sources.size() && sources.at(reference.first).kind == 0
            ? sources.at(reference.first).name : QString{});
    }
    QList<qsizetype> offsets;
    for (const auto &source : sources) {
        if (source.offset < globalEnd || source.offset >= records.size())
            throw InvalidRecord{};
        offsets.append(source.offset);
    }
    std::sort(offsets.begin(), offsets.end());
    if (std::adjacent_find(offsets.begin(), offsets.end()) != offsets.end())
        throw InvalidRecord{};
    offsets.append(records.size());

    int cellCount = 0;
    qsizetype completed = globalEnd;
    book.active = -1;
    for (int i = 0; i < sources.size(); ++i) {
        records.checkpoint();
        const auto &source = sources.at(i);
        const auto limit = *std::upper_bound(offsets.cbegin(), offsets.cend(), qsizetype(source.offset));
        const auto before = completed;
        completed += limit - source.offset;
        if (source.kind != 0) {
            book.compatibility.insert(uiText(u"独立图表或对话框工作表"));
            continue;
        }
        if (!book.validateSheetName(source.name).isEmpty())
            throw InvalidRecord{};
        Sheet sheet(source.name);
        sheet.visibility = source.visibility;
        WorksheetReader(records, book, sheet, styles, strings, referenceSheets, cellCount)
            .read(source.offset, limit, progress, before);
        if (i == active)
            book.active = int(book.sheets.size());
        book.sheets.append(std::move(sheet));
    }
    if (book.sheets.isEmpty() || !book.ensureVisibleActiveSheet()) {
        error = uiText(u"此 XLS 工作簿没有可显示的普通工作表。");
        return false;
    }
    return true;
}

}

bool readXls(const QString &path, Workbook &book, QString &error, WorkbookReadProgress *progress)
{
    const auto stop = progress ? progress->stop.get_token() : std::stop_token{};
    QByteArray bytes;
    if (!readWorkbookBytes(path, bytes, XlsBytesLimit, error, uiText(u"XLS 文件无法完整读取或超过 128 MB。"), progress))
        return false;
    if (!isCompoundFile(bytes)) {
        error = uiText(u"此文件不是 Excel 97–2003 的 XLS 工作簿。");
        return false;
    }
    if (progress)
        progress->begin(WorkbookReadStage::ExtractPackage);
    try {
        const auto storage = readWorkbookStream(bytes, stop);
        if (storage.encrypted) {
            error = uiText(u"此 XLS 工作簿已加密，无法打开。");
            return false;
        }
        if (storage.bytes.isEmpty()) {
            error = uiText(u"此 XLS 文件缺少工作簿数据流。");
            return false;
        }
        if (progress)
            progress->begin(WorkbookReadStage::ParseWorkbook);
        Workbook result;
        result.filePath = QFileInfo(path).absoluteFilePath();
        if (!readBiff(Records(storage.bytes, stop), result, error, progress) || stop.stop_requested())
            return false;
        if (storage.hasAttachments)
            result.compatibility.insert(uiText(u"旧版嵌入对象或附加数据"));
        book = std::move(result);
        return true;
    } catch (const InvalidRecord &) {
        if (!stop.stop_requested())
            error = uiText(u"XLS 文件不完整或含有无效的工作簿记录。");
        return false;
    }
}

}
