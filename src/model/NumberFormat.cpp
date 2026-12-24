#include "model/NumberFormat.h"

#include <QDate>
#include <QLocale>
#include <QRegularExpression>
#include <QTime>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

const QMap<int, QString> Formats{
    {0, {}}, {1, u"0"_s}, {2, u"0.00"_s}, {3, u"#,##0"_s}, {4, u"#,##0.00"_s},
    {9, u"0%"_s}, {10, u"0.00%"_s}, {11, u"0.00E+00"_s}, {12, u"# ?/?"_s},
    {13, u"# ??" u"/??"_s}, {14, u"m/d/yy"_s}, {15, u"d-mmm-yy"_s}, {16, u"d-mmm"_s},
    {17, u"mmm-yy"_s}, {18, u"h:mm AM/PM"_s}, {19, u"h:mm:ss AM/PM"_s},
    {20, u"h:mm"_s}, {21, u"h:mm:ss"_s}, {22, u"m/d/yy h:mm"_s}, {37, u"#,##0 ;(#,##0)"_s},
    {38, u"#,##0 ;[Red](#,##0)"_s}, {39, u"#,##0.00;(#,##0.00)"_s},
    {40, u"#,##0.00;[Red](#,##0.00)"_s}, {45, u"mm:ss"_s}, {46, u"[h]:mm:ss"_s},
    {47, u"mmss.0"_s}, {48, u"##0.0E+0"_s}, {49, u"@"_s}
};

QString unquotedFormat(QString code)
{
    static const QRegularExpression quoted(u"\"[^\"]*\"|\\\\.|\\[(?!h+\\]|m+\\]|s+\\])[^\\]]*\\]"_s,
                                           QRegularExpression::CaseInsensitiveOption);
    return code.toLower().remove(quoted);
}

NumberFormatKind codeKind(QStringView code)
{
    const bool time = code.contains(u'h') || code.contains(u's');
    const bool date = code.contains(u'y') || code.contains(u'd') || (!time && code.contains(u'm'));
    if (date)
        return time ? NumberFormatKind::DateTime : NumberFormatKind::Date;
    if (time)
        return NumberFormatKind::Time;
    return code.contains(u'%') ? NumberFormatKind::Percent : NumberFormatKind::Numeric;
}

QString calendarValue(double number, bool date1904, bool date, bool time, const QString &code)
{
    constexpr int End1900 = 2'958'466;
    constexpr int End1904 = End1900 - 1'462;
    if (number < 0 || number >= (date1904 ? End1904 : End1900))
        return u"########"_s;
    const auto day = int(std::floor(number));
    QString result;
    if (date) {
        if (!date1904 && day == 60) {
            result = u"1900-02-29"_s;
        } else {
            const QDate epoch = date1904 ? QDate(1904, 1, 1) : QDate(1899, 12, 31);
            const auto dayDate = epoch.addDays(day - (!date1904 && day > 60 ? 1 : 0));
            if (code.contains(u"\"年\""))
                result = u"%1年%2月%3日"_s.arg(dayDate.year()).arg(dayDate.month()).arg(dayDate.day());
            else if (code.startsWith(u"yyyy/"))
                result = dayDate.toString(u"yyyy/M/d"_s);
            else if (code.startsWith(u"m/d/"))
                result = dayDate.toString(code.contains(u"yyyy") ? u"M/d/yyyy"_s : u"M/d/yy"_s);
            else
                result = dayDate.toString(Qt::ISODate);
        }
    }
    if (time) {
        if (!result.isEmpty())
            result += u' ';
        const int msecs = int(std::round((number - day) * 86'400'000)) % 86'400'000;
        const auto clock = QTime::fromMSecsSinceStartOfDay(msecs);
        const bool seconds = code.contains(u's', Qt::CaseInsensitive);
        if (code.contains(u"AM/PM", Qt::CaseInsensitive))
            result += clock.toString(seconds ? u"h:mm:ss AP"_s : u"h:mm AP"_s);
        else
            result += clock.toString(seconds ? u"HH:mm:ss"_s : u"HH:mm"_s);
    }
    return result;
}

QString fractionValue(double numeric, QStringView pattern)
{
    const auto value = std::abs(numeric);
    if (value > 1e15)
        return QString::number(numeric, 'g', 15);
    auto whole = qint64(std::floor(value));
    const auto fraction = value - whole;
    int bestTop = 0;
    int bestBottom = 1;
    double error = fraction;
    const int limit = pattern.sliced(pattern.indexOf(u'/') + 1).count(u'?') >= 2 ? 99 : 9;
    for (int denominator = 1; denominator <= limit; ++denominator) {
        const auto numerator = qRound(fraction * denominator);
        const auto residual = std::abs(fraction - double(numerator) / denominator);
        if (residual < error) {
            error = residual;
            bestTop = numerator;
            bestBottom = denominator;
        }
    }
    if (bestTop == bestBottom) {
        ++whole;
        bestTop = 0;
    }
    QString output = whole || !bestTop ? QString::number(whole) : QString{};
    if (bestTop)
        output += (output.isEmpty() ? QString{} : u" "_s) + u"%1/%2"_s.arg(bestTop).arg(bestBottom);
    if (numeric < 0 && (whole || bestTop))
        output.prepend(u'-');
    return output;
}

}

QString builtinNumberFormat(int id)
{
    if (id >= 27 && id <= 36)
        return u"yyyy-mm-dd"_s;
    if (id >= 50 && id <= 58)
        return u"yyyy-mm-dd"_s;
    return Formats.value(id);
}

int builtinNumberFormatId(const QString &format)
{
    for (auto it = Formats.cbegin(); it != Formats.cend(); ++it) {
        if (it.value() == format)
            return it.key();
    }
    return -1;
}

NumberFormatKind numberFormatKind(QStringView code)
{
    if (code.isEmpty() || code.compare(u"General", Qt::CaseInsensitive) == 0)
        return NumberFormatKind::General;
    if (code == u"@")
        return NumberFormatKind::Text;
    return codeKind(unquotedFormat(code.toString().section(u';', 0, 0)));
}

std::optional<double> excelDateSerial(QDate date, bool date1904)
{
    if (!date.isValid())
        return std::nullopt;
    const auto epoch = date1904 ? QDate(1904, 1, 1) : QDate(1899, 12, 31);
    const auto days = epoch.daysTo(date);
    return days + (!date1904 && days >= 60 ? 1 : 0);
}

QDate dateFromExcelSerial(double serial, bool date1904)
{
    if (!std::isfinite(serial) || serial < -800'000 || serial >= 3'000'000)
        return {};
    const auto day = qint64(std::floor(serial));
    if (!date1904 && day == 60)
        return {};
    const auto epoch = date1904 ? QDate(1904, 1, 1) : QDate(1899, 12, 31);
    return epoch.addDays(day - int(!date1904 && day > 60));
}

QString displayValue(const Value &value, const CellStyle &style, bool date1904)
{
    if (value.type != Value::Number || style.numberFormat.isEmpty()
        || style.numberFormat.compare(u"General", Qt::CaseInsensitive) == 0)
        return value.display();

    static const QRegularExpression decimal(u"\\.([0#]+)"_s);
    static const QRegularExpression currency(u"[$¥￥€£]"_s);
    const auto sections = style.numberFormat.split(u';');
    const bool negativeSection = value.number < 0 && sections.size() >= 2;
    const auto raw = sections.at(negativeSection ? 1 : value.number == 0 && sections.size() >= 3 ? 2 : 0);
    const auto format = unquotedFormat(raw);
    const auto kind = codeKind(format);
    const bool hasTime = kind == NumberFormatKind::Time || kind == NumberFormatKind::DateTime;
    const bool hasDate = kind == NumberFormatKind::Date || kind == NumberFormatKind::DateTime;
    if (hasDate || hasTime)
        return calendarValue(value.number, date1904, hasDate, hasTime, raw);
    if (format.contains(u'/') && format.contains(u'?'))
        return fractionValue(value.number, format);
    if (value.number == 0 && raw.contains(u'*') && raw.contains(u"\"-\"")) {
        const auto symbol = currency.match(raw);
        return symbol.hasMatch() ? symbol.captured() + u" –"_s : u"–"_s;
    }

    const auto decimals = decimal.match(format).capturedView(1);
    const int precision = qMin(12, int(decimals.size()));
    const bool percent = kind == NumberFormatKind::Percent;
    double number = negativeSection ? std::abs(value.number) : value.number;
    if (percent)
        number *= 100;
    if (format.contains(u"e+"))
        return QString::number(number, 'E', precision);
    if (!format.contains(u'0') && !format.contains(u'#'))
        return value.display();

    auto locale = QLocale(QLocale::English, QLocale::UnitedStates);
    if (!format.contains(u","))
        locale.setNumberOptions(QLocale::OmitGroupSeparator);
    auto result = locale.toString(number, 'f', precision);
    for (auto i = decimals.size(); i > 0 && decimals.at(i - 1) == u'#' && result.endsWith(u'0'); --i)
        result.chop(1);
    if (result.endsWith(u'.'))
        result.chop(1);
    const auto symbol = currency.match(raw);
    if (symbol.hasMatch())
        result.prepend(symbol.capturedView());
    if (percent)
        result += u'%';
    if (negativeSection && raw.contains(u'('))
        result = u'(' + result + u')';
    else if (negativeSection)
        result.prepend(u'-');
    return result;
}

}
