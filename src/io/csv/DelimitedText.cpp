#include "io/csv/DelimitedText.h"
#include "ui/UiLanguage.h"

using namespace Qt::StringLiterals;

namespace hump {

bool parseDelimited(QStringView text, QChar delimiter, TextRows &rows, QString &error,
                    qsizetype cellLimit, std::stop_token stop, bool strictQuotes, WorkbookReadProgress *progress)
{
    TextRows result;
    QStringList row;
    QString field;
    bool quoted = false;
    bool fieldStarted = false;
    bool closedQuote = false;
    qsizetype cells = 0;
    const auto appendField = [&] {
        row.append(std::move(field));
        field.clear();
        fieldStarted = false;
        closedQuote = false;
        return ++cells <= cellLimit && row.size() <= MaxColumns;
    };
    const auto appendRow = [&] {
        if (!appendField())
            return false;
        result.append(std::move(row));
        row.clear();
        return result.size() <= MaxRows;
    };
    qsizetype checkpoint = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (i >= checkpoint) {
            if (stop.stop_requested())
                return false;
            if (progress)
                progress->report(i, text.size());
            checkpoint = i + 4096;
        }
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
                closedQuote = true;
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
        } else if (closedQuote && strictQuotes) {
            if (letter != u' ' && letter != u'	') {
                error = uiText(u"CSV 引号结束后应为分隔符或换行。");
                return false;
            }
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
    if (stop.stop_requested())
        return false;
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

}
