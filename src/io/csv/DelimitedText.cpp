#include "io/csv/DelimitedText.h"
#include "ui/UiLanguage.h"
#include "model/CellInput.h"
#include <QFile>
#include <QStringDecoder>

using namespace Qt::StringLiterals;

namespace hump {

bool parseDelimited(QStringView text, QChar delimiter, TextRows &rows, QString &error, qsizetype cellLimit)
{
    TextRows result;
    QStringList row;
    QString field;
    bool quoted = false;
    bool fieldStarted = false;
    qsizetype cells = 0;
    const auto appendField = [&] {
        row.append(std::move(field));
        field.clear();
        fieldStarted = false;
        return ++cells <= cellLimit && row.size() <= MaxColumns;
    };
    const auto appendRow = [&] {
        if (!appendField())
            return false;
        result.append(std::move(row));
        row.clear();
        return result.size() <= MaxRows;
    };
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto letter = text.at(i);
        bool ok = true;
        if (quoted) {
            if (letter != u'"') {
                field += letter;
            } else if (i + 1 < text.size() && text.at(i + 1) == u'"') {
                field += letter;
                ++i;
            } else {
                quoted = false;
            }
        } else if (letter == u'"' && !fieldStarted) {
            fieldStarted = true;
            quoted = true;
        } else if (letter == delimiter) {
            ok = appendField();
        } else if (letter == u'\r' || letter == u'\n') {
            if (letter == u'\r' && i + 1 < text.size() && text.at(i + 1) == u'\n')
                ++i;
            ok = appendRow();
        } else {
            fieldStarted = true;
            field += letter;
        }
        if (!ok) {
            error = uiText(u"文本数据超过可导入的行数、列数或单元格数量。");
            return false;
        }
        if (field.size() > MaxCellText) {
            error = uiText(u"数据中有单元格超过 32,767 个字符。");
            return false;
        }
    }
    if (quoted) {
        error = uiText(u"文本数据中有未闭合的引号。");
        return false;
    }
    if ((fieldStarted || !row.isEmpty()) && !appendRow()) {
        error = uiText(u"文本数据超过可导入的行数、列数或单元格数量。");
        return false;
    }
    rows = std::move(result);
    return true;
}

QString writeDelimited(const TextRows &rows, QChar delimiter)
{
    QStringList lines;
    lines.reserve(rows.size());
    for (auto row : rows) {
        for (auto &field : row) {
            if (field.contains(delimiter) || field.contains(u'"') || field.contains(u'\r') || field.contains(u'\n'))
                field = u'"' + field.replace(u"\""_s, u"\"\""_s) + u'"';
        }
        lines.append(row.join(delimiter));
    }
    return lines.join(u'\n');
}

bool readCsv(const QString &path, Workbook &book, QString &error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    constexpr qint64 limit = 64 * 1024 * 1024;
    const auto bytes = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > limit) {
        error = uiText(u"CSV 文件无法完整读取或超过 64 MB。");
        return false;
    }
    const auto encoding = QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8);
    QStringDecoder decoder(encoding);
    const QString text = decoder(bytes);
    if (decoder.hasError()) {
        error = uiText(u"CSV 文本编码无效，请使用 UTF-8 或带 BOM 的 Unicode 编码。");
        return false;
    }
    TextRows rows;
    if (!parseDelimited(text, u',', rows, error))
        return false;
    Workbook result = Workbook::blank();
    auto &sheet = result.sheets[0];
    for (int row = 0; row < rows.size(); ++row) {
        for (int column = 0; column < rows.at(row).size(); ++column) {
            const auto &text = rows.at(row).at(column);
            if (text.isEmpty())
                continue;
            sheet.setCell({row, column}, inputCell(result, {}, text, CellInputSource::Csv));
        }
    }
    book = std::move(result);
    return true;
}

}
