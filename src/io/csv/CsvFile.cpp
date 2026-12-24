#include "io/csv/DelimitedText.h"
#include "model/CellInput.h"
#include "ui/UiLanguage.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#ifdef OWLOFFICE_CSV_GB18030
#include <cerrno>
#include <iconv.h>
#endif

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr qsizetype CsvByteLimit = 64 * 1024 * 1024;

bool readBytes(const QString &path, QByteArray &bytes, QString &error, WorkbookReadProgress *progress = nullptr)
{
    return readWorkbookBytes(path, bytes, CsvByteLimit, error, uiText(u"CSV 文件无法完整读取或超过 64 MB。"), progress);
}

#ifdef OWLOFFICE_CSV_GB18030
std::optional<QByteArray> transcode(QByteArray input, const char *from, const char *to)
{
    const auto converter = iconv_open(to, from);
    if (converter == reinterpret_cast<iconv_t>(-1))
        return std::nullopt;
    QByteArray output;
    char *cursor = input.data();
    size_t remaining = size_t(input.size());
    bool converted = true;
    while (remaining) {
        std::array<char, 8192> buffer;
        char *destination = buffer.data();
        size_t available = buffer.size();
        const auto status = iconv(converter, &cursor, &remaining, &destination, &available);
        output.append(buffer.data(), qsizetype(buffer.size() - available));
        if ((status == size_t(-1) && errno != E2BIG) || output.size() > 4 * CsvByteLimit) {
            converted = false;
            break;
        }
    }
    iconv_close(converter);
    return converted ? std::optional(std::move(output)) : std::nullopt;
}
#endif

bool decodeCsv(CsvSource &format, QString &text, QString &error)
{
    const auto encoding = QStringConverter::encodingForData(format.bytes);
    format.bom = encoding.has_value();
    format.encoding = encoding.value_or(QStringConverter::Utf8);
    QStringDecoder decoder(format.encoding);
    text = decoder(format.bytes);
    if (!decoder.hasError() && !text.contains(QChar::Null))
        return true;
#ifdef OWLOFFICE_CSV_GB18030
    if (!format.bom && !format.bytes.contains('\0')) {
        if (const auto utf8 = transcode(format.bytes, "GB18030", "UTF-8")) {
            text = QString::fromUtf8(*utf8);
            format.gb18030 = true;
            return true;
        }
    }
#endif
    error = uiText(u"CSV 文本编码无效，请使用 UTF-8 或带 BOM 的 Unicode 编码。");
    return false;
}

QStringView csvDialect(const QString &text, CsvSource &format)
{
    auto data = QStringView(text);
    if (data.size() >= 5 && data.first(4).compare(u"sep=", Qt::CaseInsensitive) == 0
        && QStringView(u",;\t").contains(data.at(4))
        && (data.size() == 5 || QStringView(u"\r\n").contains(data.at(5)))) {
        format.separatorDirective = data.first(5).toString();
        format.delimiter = data.at(4);
        data = data.sliced(5);
        if (!data.isEmpty()) {
            format.newline = data.startsWith(u"\r\n") ? u"\r\n"_s : data.first(1).toString();
            data = data.sliced(format.newline.size());
        }
    }
    constexpr std::array<QChar, 3> separators{u',', u';', u'\t'};
    QList<std::array<int, 3>> sample;
    std::array<int, 3> counts{};
    bool quoted = false, fieldStart = true, hasData = false, foundNewline = false;
    for (qsizetype i = 0; i < data.size() && sample.size() < 8; ++i) {
        const auto ch = data.at(i);
        if (quoted) {
            if (ch == u'"') {
                if (i + 1 < data.size() && data.at(i + 1) == u'"')
                    ++i;
                else
                    quoted = false;
            }
        } else if (ch == u'"' && fieldStart) {
            quoted = true;
            fieldStart = false;
            hasData = true;
        } else if (ch == u'\r' || ch == u'\n') {
            const bool crlf = ch == u'\r' && i + 1 < data.size() && data.at(i + 1) == u'\n';
            if (!foundNewline && format.separatorDirective.isEmpty())
                format.newline = data.sliced(i, crlf ? 2 : 1).toString();
            foundNewline = true;
            if (crlf)
                ++i;
            if (hasData)
                sample.append(counts);
            counts = {};
            hasData = false;
            fieldStart = true;
        } else {
            const auto separator = std::find(separators.begin(), separators.end(), ch);
            fieldStart = separator != separators.end();
            if (fieldStart)
                ++counts[size_t(separator - separators.begin())];
            hasData = true;
        }
    }
    if (hasData && sample.size() < 8)
        sample.append(counts);
    if (format.separatorDirective.isEmpty() && !sample.isEmpty()) {
        // The header helps distinguish field separators from decimal commas in data rows.
        qsizetype best = sample.size() > 1 ? 1 : 0;
        for (size_t i = 0; i < separators.size(); ++i) {
            const int headerCount = sample.first()[i];
            if (headerCount == 0)
                continue;
            const auto matches = std::count_if(sample.cbegin(), sample.cend(),
                [headerCount, i](const auto &row) { return row[i] == headerCount; });
            if (matches > best) {
                best = matches;
                format.delimiter = separators[i];
            }
        }
    }
    format.finalNewline = data.endsWith(u'\n') || data.endsWith(u'\r');
    return data;
}

Value csvValue(const QString &text)
{
    // Most numeric fields are integers. Keep leading-zero identifiers and long digits as text.
    auto digits = QStringView(text);
    const bool negative = digits.startsWith(u'-');
    if (negative || digits.startsWith(u'+'))
        digits = digits.sliced(1);
    if (digits.isEmpty())
        return Value::string(text);
    const auto first = digits.front();
    if (first != u'.' && (first < u'0' || first > u'9'))
        return Value::string(text);
    if (digits.size() <= 15 && (first != u'0' || digits.size() == 1)) {
        quint64 value = 0;
        qsizetype i = 0;
        while (i < digits.size() && digits.at(i) >= u'0' && digits.at(i) <= u'9') {
            value = value * 10 + (digits.at(i).unicode() - u'0');
            ++i;
        }
        if (i == digits.size())
            return Value::numeric(negative ? -double(value) : double(value));
    }
    static const QRegularExpression decimal(u"^[+-]?((?:0|[1-9][0-9]*)(?:\\.[0-9]*)?|\\.[0-9]+)(?:[eE][+-]?[0-9]+)?$"_s);
    const auto match = decimal.match(text);
    if (match.hasMatch()) {
        int significantDigits = 0;
        for (const auto digit : match.capturedView(1)) {
            if (digit != u'.' && (significantDigits || digit != u'0'))
                ++significantDigits;
        }
        bool valid = false;
        const auto number = text.toDouble(&valid);
        if (significantDigits <= 15 && valid && std::isfinite(number) && (number != 0 || significantDigits == 0))
            return Value::numeric(number);
    }
    return Value::string(text);
}

bool csvRows(const Workbook &book, const FormulaResults &results, const CsvSource &format,
             CsvSource &output, QString &error)
{
    const auto &sheet = book.sheets.at(book.active);
    output = format;
    const bool reuseOriginal = book.sheets.size() == 1 || sheet.name == format.sheetName;
    output.rows = reuseOriginal ? format.rows : TextRows{};
    output.cells = sheet.cells();
    output.sheetName = sheet.name;
    if (reuseOriginal) {
        for (auto it = format.cells.cbegin(); it != format.cells.cend(); ++it) {
            const auto current = output.cells.constFind(it.key());
            if (current != output.cells.cend() && current->hasContent())
                continue;
            const auto address = Address::fromKey(it.key());
            if (address.row < output.rows.size() && address.column < output.rows.at(address.row).size())
                output.rows[address.row][address.column].clear();
        }
    }

    qsizetype cellCount = 0;
    for (const auto &row : output.rows)
        cellCount += row.size();
    for (auto it = output.cells.cbegin(); it != output.cells.cend(); ++it) {
        const auto &cell = it.value();
        if (!cell.hasContent())
            continue;
        const auto address = Address::fromKey(it.key());
        if (reuseOriginal && cell.formula.isEmpty() && address.row < format.rows.size()
            && address.column < format.rows.at(address.row).size()) {
            const auto before = format.cells.constFind(it.key());
            if (before != format.cells.cend() && before->formula.isEmpty() && before->value == cell.value)
                continue;
        }
        if (address.row >= output.rows.size()) {
            cellCount += address.row + 1 - output.rows.size();
            output.rows.resize(address.row + 1);
        }
        auto &row = output.rows[address.row];
        if (address.column >= row.size()) {
            cellCount += address.column + 1 - qMax<qsizetype>(1, row.size());
            if (cellCount > MaxDelimitedCells) {
                error = uiText(u"文本数据超过可导入的行数、列数或单元格数量。");
                return false;
            }
            row.resize(address.column + 1);
        }
        const auto value = calculatedValue(cell, results, book.active, address);
        row[address.column] = cell.formula.isEmpty() && value.type == Value::Number ? cellInputText(book, cell) : value.display();
    }
    return true;
}

std::optional<QByteArray> encodeCsv(const CsvSource &format)
{
    QString content;
    if (!format.separatorDirective.isEmpty())
        content = format.separatorDirective + format.newline;
    for (qsizetype r = 0; r < format.rows.size(); ++r) {
        const auto &row = format.rows.at(r);
        for (qsizetype c = 0; c < row.size(); ++c) {
            if (c)
                content += format.delimiter;
            auto field = row.at(c);
            if (field.contains(format.delimiter) || field.contains(u'"') || field.contains(u'\r') || field.contains(u'\n'))
                field = u'"' + field.replace(u"\""_s, u"\"\""_s) + u'"';
            content += field;
        }
        if (r + 1 < format.rows.size() || format.finalNewline || row.isEmpty() || (row.size() == 1 && row.first().isEmpty()))
            content += format.newline;
        if (content.size() > CsvByteLimit)
            return std::nullopt;
    }
#ifdef OWLOFFICE_CSV_GB18030
    if (format.gb18030)
        return transcode(content.toUtf8(), "UTF-8", "GB18030");
#endif
    QStringEncoder encoder(format.encoding, format.bom ? QStringConverter::Flag::WriteBom : QStringConverter::Flag::Default);
    QByteArray bytes = encoder(content);
    return !encoder.hasError() ? std::optional(std::move(bytes)) : std::nullopt;
}

}

bool readCsv(const QString &path, Workbook &book, QString &error, WorkbookReadProgress *progress, CsvSource *source)
{
    const auto stop = progress ? progress->stop.get_token() : std::stop_token{};
    CsvSource format;
    if (!readBytes(path, format.bytes, error, progress))
        return false;
    if (progress)
        progress->begin(WorkbookReadStage::ParseWorkbook);
    QString text;
    if (!decodeCsv(format, text, error))
        return false;
    const auto data = csvDialect(text, format);
    if (!parseDelimited(data, format.delimiter, format.rows, error, MaxDelimitedCells, stop, true, progress))
        return false;
    if (progress)
        progress->begin(WorkbookReadStage::BuildSheet);
    Workbook result = Workbook::blank();
    result.filePath = QFileInfo(path).absoluteFilePath();
    auto &sheet = result.sheets[0];
    int textStyle = -1;
    int multilineStyle = -1;
    for (int row = 0; row < format.rows.size(); ++row) {
        if (stop.stop_requested())
            return false;
        if (progress && row % 256 == 0)
            progress->report(row, format.rows.size());
        const auto &fields = format.rows.at(row);
        for (int column = 0; column < fields.size(); ++column) {
            const auto &value = fields.at(column);
            if (value.isEmpty())
                continue;
            Cell cell;
            cell.value = csvValue(value);
            const bool multiline = value.contains(u'\n') || value.contains(u'\r');
            if (cell.value.type == Value::Text) {
                auto &index = multiline ? multilineStyle : textStyle;
                if (index < 0) {
                    CellStyle style;
                    style.numberFormat = u"@"_s;
                    style.wrap = multiline;
                    index = result.registerStyle(style);
                }
                cell.style = index;
            }
            if (multiline) {
                const auto clean = QString(value).replace(u"\r\n"_s, u"\n"_s);
                const auto lines = clean.count(u'\n') + clean.count(u'\r') + 1;
                sheet.rowHeights[row] = qMax(sheet.rowHeights.value(row), int(qMin<qsizetype>(545, lines * sheet.defaultRowHeight)));
            }
            sheet.setCell({row, column}, std::move(cell));
        }
    }
    if (stop.stop_requested())
        return false;
    if (source) {
        format.cells = sheet.cells();
        format.sheetName = sheet.name;
        *source = std::move(format);
    }
    book = std::move(result);
    return true;
}

bool writeCsv(const QString &path, const Workbook &book, const FormulaResults &results, const CsvSource &format,
              bool overwriteOriginal, CsvSource &saved, QString &error)
{
    if (book.active < 0 || book.active >= book.sheets.size())
        return false;
    CsvSource output;
    if (!csvRows(book, results, format, output, error))
        return false;
    if (output.rows != format.rows) {
        auto bytes = encodeCsv(output);
        if (!bytes || bytes->size() > CsvByteLimit) {
            error = uiText(u"无法用原编码写入 CSV，或保存结果超过 64 MB。");
            return false;
        }
        output.bytes = std::move(*bytes);
    }
    if (overwriteOriginal) {
        QByteArray current;
        if (!readBytes(path, current, error))
            return false;
        if (current != format.bytes) {
            error = uiText(u"原文件已被其他程序修改。请重新打开文件，或将当前编辑另存到其他位置。");
            return false;
        }
        if (output.bytes == current) {
            saved = std::move(output);
            return true;
        }
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(output.bytes) != output.bytes.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    saved = std::move(output);
    return true;
}

}
