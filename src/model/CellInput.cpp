#include "model/CellInput.h"
#include "formula/FormulaEngine.h"
#include "formula/References.h"
#include "model/NumberFormat.h"

#include <QRegularExpression>
#include <QTime>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

struct ParsedNumber
{
    double value;
    QString suggestedFormat;
};

std::optional<double> decimal(QStringView text, bool grouped = false)
{
    auto input = text.trimmed().toString();
    if (grouped && input.contains(u',')) {
        static const QRegularExpression pattern(u"^[+-]?[0-9]{1,3}(?:,[0-9]{3})+(?:\\.[0-9]+)?$"_s);
        if (!pattern.match(input).hasMatch())
            return std::nullopt;
        input.remove(u',');
    }
    bool ok = false;
    const auto number = input.toDouble(&ok);
    return ok && std::isfinite(number) ? std::optional(number) : std::nullopt;
}

QString decimalPlaces(QStringView number)
{
    static const QRegularExpression pattern(u"\\.([0-9]+)$"_s);
    const int precision = qMin(12, int(pattern.matchView(number.trimmed()).capturedLength(1)));
    return precision ? u'.' + QString(precision, u'0') : QString{};
}

std::optional<ParsedNumber> percent(QStringView text, bool grouped)
{
    if (!text.endsWith(u'%'))
        return std::nullopt;
    const auto body = text.chopped(1);
    const auto value = decimal(body, grouped);
    if (!value)
        return std::nullopt;
    return ParsedNumber{*value / 100, u'0' + decimalPlaces(body) + u'%'};
}

std::optional<ParsedNumber> currency(QStringView text)
{
    if (text.size() < 2 || !QStringView(u"¥￥$€£").contains(text.front()))
        return std::nullopt;
    const auto body = text.sliced(1);
    const auto value = decimal(body, true);
    if (!value)
        return std::nullopt;
    return ParsedNumber{*value, text.front() + u"#,##0"_s + decimalPlaces(body)};
}

std::optional<ParsedNumber> timeInput(QStringView text)
{
    static const QRegularExpression pattern(u"^([0-9]{1,2}):([0-9]{1,2})(?::([0-9]{1,2}))?$"_s);
    const auto match = pattern.matchView(text);
    if (!match.hasMatch())
        return std::nullopt;
    const QTime time(match.capturedView(1).toInt(), match.capturedView(2).toInt(), match.capturedView(3).toInt());
    if (!time.isValid())
        return std::nullopt;
    return ParsedNumber{time.msecsSinceStartOfDay() / 86'400'000.0,
                        match.hasCaptured(3) ? u"hh:mm:ss"_s : u"hh:mm"_s};
}

std::optional<ParsedNumber> calendarInput(QStringView text, bool date1904)
{
    static const QRegularExpression separated(u"^([0-9]{4})([-/.])([0-9]{1,2})\\2([0-9]{1,2})(?:[T ]+(.+))?$"_s);
    static const QRegularExpression chinese(u"^([0-9]{4})(年)([0-9]{1,2})月([0-9]{1,2})日(?: +(.+))?$"_s);
    auto match = separated.matchView(text);
    if (!match.hasMatch())
        match = chinese.matchView(text);
    if (!match.hasMatch())
        return timeInput(text);
    const int year = match.capturedView(1).toInt();
    const int month = match.capturedView(3).toInt();
    const int day = match.capturedView(4).toInt();
    auto serial = excelDateSerial(QDate(year, month, day), date1904);
    if (!date1904 && year == 1900 && month == 2 && day == 29)
        serial = 60;
    if (!serial || *serial < 0)
        return std::nullopt;
    auto format = u"yyyy-mm-dd"_s;
    if (match.hasCaptured(5)) {
        const auto time = timeInput(match.capturedView(5).trimmed());
        if (!time)
            return std::nullopt;
        *serial += time->value;
        format += u' ' + time->suggestedFormat;
    }
    return ParsedNumber{*serial, std::move(format)};
}

std::optional<ParsedNumber> parseNumber(QStringView text, NumberFormatKind current, bool date1904,
                                        CellInputSource source)
{
    const bool general = current == NumberFormatKind::General;
    if (auto value = percent(text, source == CellInputSource::Editor))
        return value;

    if (source == CellInputSource::Editor) {
        if (general || current == NumberFormatKind::Numeric) {
            if (auto value = currency(text))
                return value;
        }
        if (general || current == NumberFormatKind::Date || current == NumberFormatKind::Time
            || current == NumberFormatKind::DateTime) {
            if (auto value = calendarInput(text, date1904))
                return value;
        }
    }
    const auto value = decimal(text, source == CellInputSource::Editor && !general);
    if (!value)
        return std::nullopt;
    return ParsedNumber{current == NumberFormatKind::Percent ? *value / 100 : *value, {}};
}

}

Cell inputCell(Workbook &book, const Cell &previous, const QString &input, CellInputSource source)
{
    Cell cell;
    cell.style = previous.style;
    cell.note = previous.note;
    cell.noteAuthor = previous.noteAuthor;
    cell.comments = previous.comments;
    const auto text = input.left(MaxCellText);
    if (text.isEmpty())
        return cell;

    const bool editing = source == CellInputSource::Editor;
    const auto format = numberFormatKind(book.style(cell.style).numberFormat);
    if (text.startsWith(u'\'') || (text.startsWith(u'=') && !editing) || format == NumberFormatKind::Text) {
        cell.value = Value::string(editing && text.startsWith(u'\'') ? text.sliced(1) : text);
    } else if (text.startsWith(u'=') && text.size() > 1) {
        cell.formula = text.sliced(1);
        if (cell.formula == previous.formula)
            cell.savedResult = previous.savedResult;
        if (format == NumberFormatKind::General) {
            const auto suggested = suggestedFormulaNumberFormat(cell.formula);
            if (!suggested.isEmpty()) {
                auto style = book.style(cell.style);
                style.numberFormat = suggested;
                cell.style = book.registerStyle(style);
            }
        }
    } else if (text.compare(u"TRUE", Qt::CaseInsensitive) == 0 || text.compare(u"FALSE", Qt::CaseInsensitive) == 0) {
        cell.value = Value::boolean(text.compare(u"TRUE", Qt::CaseInsensitive) == 0);
    } else if (const auto number = parseNumber(QStringView(text).trimmed(), format, book.date1904, source)) {
        cell.value = Value::numeric(number->value);
        if (format == NumberFormatKind::General && !number->suggestedFormat.isEmpty()) {
            auto style = book.style(cell.style);
            style.numberFormat = number->suggestedFormat;
            cell.style = book.registerStyle(style);
        }
    } else {
        cell.value = Value::string(text);
    }
    return cell;
}

QString cellInputText(const Workbook &book, const Cell &cell)
{
    if (!cell.formula.isEmpty())
        return u'=' + displayWorkbookFormula(book, cell.formula);
    if (cell.value.type != Value::Number)
        return cell.entry();
    const auto &style = book.style(cell.style);
    const auto kind = numberFormatKind(style.numberFormat);
    if (kind == NumberFormatKind::Percent) {
        const double percent = cell.value.number * 100;
        if (std::isfinite(percent))
            return Value::numeric(percent).display() + u'%';
    } else if (kind == NumberFormatKind::Date || kind == NumberFormatKind::Time || kind == NumberFormatKind::DateTime) {
        auto editStyle = style;
        if (kind == NumberFormatKind::Time)
            editStyle.numberFormat = u"hh:mm:ss"_s;
        else if (kind == NumberFormatKind::Date)
            editStyle.numberFormat = u"yyyy-mm-dd"_s;
        else if (kind == NumberFormatKind::DateTime)
            editStyle.numberFormat = u"yyyy-mm-dd hh:mm:ss"_s;
        const auto shown = displayValue(cell.value, editStyle, book.date1904);
        if (!shown.startsWith(u'#'))
            return shown;
    }
    return cell.entry();
}

}
