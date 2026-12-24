#include "model/HomeFormats.h"

#include "model/NumberFormat.h"
#include "formula/References.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

bool hasValue(const Sheet &sheet, Range range)
{
    bool found = false;
    forEachCell(sheet, range, [&](Address, const Cell &cell) { found |= cell.hasContent(); });
    return found;
}

class RegionEdge
{
public:
    bool hasData(const Sheet &sheet, bool horizontal, int index, int first, int last)
    {
        const auto containsData = [&](int a, int b) {
            return a <= b && hasValue(sheet, horizontal ? Range{{index, a}, {index, b}} : Range{{a, index}, {b, index}});
        };
        // An edge that did not move only needs to check the newly added cells.
        const bool found = index != m_index ? containsData(first, last)
            : containsData(first, m_first - 1) || containsData(m_last + 1, last);
        m_index = index;
        m_first = first;
        m_last = last;
        return found;
    }

private:
    int m_index = -1;
    int m_first = 0;
    int m_last = -1;
};

bool matches(const ConditionalFormat &rule, const Value &value, const QHash<QString, int> &counts)
{
    switch (rule.kind) {
    case ConditionalFormat::Kind::Text:
        return value.display().contains(rule.text, Qt::CaseInsensitive);
    case ConditionalFormat::Kind::Duplicate:
        return !value.display().isEmpty() && counts.value(value.display().toCaseFolded()) > 1;
    default:
        if (value.type != Value::Number)
            return false;
        break;
    }
    switch (rule.kind) {
    case ConditionalFormat::Kind::Greater: return value.number > rule.first;
    case ConditionalFormat::Kind::Less: return value.number < rule.first;
    case ConditionalFormat::Kind::Between: return value.number >= rule.first && value.number <= rule.second;
    case ConditionalFormat::Kind::Equal: return value.number == rule.first;
    default: return false;
    }
}

QColor blend(const QColor &first, const QColor &last, double fraction)
{
    const auto channel = [fraction](int a, int b) { return qRound(std::lerp(double(a), double(b), fraction)); };
    return QColor(channel(first.red(), last.red()), channel(first.green(), last.green()), channel(first.blue(), last.blue()));
}

}

Range currentRegion(const Sheet &sheet, Address origin)
{
    if (!origin.isValid())
        return {};
    Range region{origin, origin};
    RegionEdge top, bottom, left, right;
    for (;;) {
        const auto previous = region;
        const auto a = region.first;
        const auto b = region.last;
        if (a.row > 0 && top.hasData(sheet, true, a.row - 1, a.column, b.column))
            --region.first.row;
        if (b.row + 1 < MaxRows && bottom.hasData(sheet, true, b.row + 1, a.column, b.column))
            ++region.last.row;
        if (a.column > 0 && left.hasData(sheet, false, a.column - 1, region.first.row, region.last.row))
            --region.first.column;
        if (b.column + 1 < MaxColumns && right.hasData(sheet, false, b.column + 1, region.first.row, region.last.row))
            ++region.last.column;
        if (previous == region)
            return region;
    }
}

bool validDateFilterGroup(DateFilterGroup group)
{
    return group.year >= 1 && group.year <= 9999 && group.month >= 0 && group.day >= 0
        && (group.month || !group.day) && QDate(group.year, qMax(1, group.month), qMax(1, group.day)).isValid();
}

QSet<int> dateFilterKeys(const QList<DateFilterGroup> &groups)
{
    QSet<int> keys;
    keys.reserve(groups.size());
    for (const auto &group : groups)
        keys.insert(group.year * 10'000 + group.month * 100 + group.day);
    return keys;
}

bool matchesDateFilter(const Value &value, const QSet<int> &keys, bool date1904)
{
    if (value.type != Value::Number || keys.isEmpty())
        return false;
    const auto date = dateFromExcelSerial(value.number, date1904);
    if (!date.isValid())
        return false;
    const int year = date.year() * 10'000;
    const int month = year + date.month() * 100;
    return keys.contains(year) || keys.contains(month) || keys.contains(month + date.day());
}

QSet<int> filteredRows(const Sheet &sheet, const FormulaResults &results, int sheetIndex, std::stop_token stop, bool date1904)
{
    QSet<int> hidden;
    const auto &filter = sheet.filter;
    if (!filter.range.isValid() || !filter.isActive())
        return hidden;
    struct Criterion {
        QString operation;
        QString operand;
        std::optional<double> number;
        QRegularExpression pattern;
        bool matches(const Value &value) const
        {
            if (number && value.type != Value::Number)
                return false;
            if (operation == u"equal" || operation == u"notEqual") {
                const bool equal = number ? value.number == *number : pattern.match(value.display()).hasMatch();
                return operation == u"equal" ? equal : !equal;
            }
            const int order = number ? (value.number > *number) - (value.number < *number)
                                     : value.display().compare(operand, Qt::CaseInsensitive);
            if (operation == u"greaterThan") return order > 0;
            if (operation == u"greaterThanOrEqual") return order >= 0;
            if (operation == u"lessThan") return order < 0;
            return order <= 0;
        }
    };
    struct ColumnConditions
    {
        int column;
        bool all;
        QList<Criterion> criteria;
    };
    QList<ColumnConditions> compiled;
    QMap<int, QSet<int>> dateKeys;
    for (auto it = filter.dates.cbegin(); it != filter.dates.cend(); ++it)
        dateKeys.insert(it.key(), dateFilterKeys(it.value()));
    for (auto it = filter.conditions.cbegin(); it != filter.conditions.cend(); ++it) {
        auto &column = compiled.emplaceBack(ColumnConditions{it.key(), it->all, {}});
        for (const auto &item : it->criteria) {
            QString pattern = u"\\A"_s;
            for (qsizetype i = 0; i < item.operand.size(); ++i) {
                const auto character = item.operand.at(i);
                if (character == u'~' && i + 1 < item.operand.size() && QStringView(u"~*?").contains(item.operand.at(i + 1)))
                    pattern += QRegularExpression::escape(item.operand.mid(++i, 1));
                else if (character == u'*')
                    pattern += u".*";
                else if (character == u'?')
                    pattern += u'.';
                else
                    pattern += QRegularExpression::escape(item.operand.mid(i, 1));
            }
            bool numeric = false;
            const auto number = item.operand.toDouble(&numeric);
            column.criteria.append({item.operation, item.operand, numeric && std::isfinite(number) ? std::optional(number) : std::nullopt,
                QRegularExpression(pattern + u"\\z"_s, QRegularExpression::CaseInsensitiveOption
                                                           | QRegularExpression::DotMatchesEverythingOption)});
        }
    }
    for (int row = filter.range.first.row + 1; row <= filter.range.last.row; ++row) {
        if ((row & 1023) == 0 && stop.stop_requested())
            return {};
        const auto valueAt = [&](int column) {
            const Address at{row, column};
            const auto it = sheet.cells().constFind(at.key());
            return it == sheet.cells().cend() ? Value{} : calculatedValue(it.value(), results, sheetIndex, at);
        };
        bool show = true;
        for (auto it = filter.values.cbegin(); it != filter.values.cend() && show; ++it) {
            const auto value = valueAt(it.key());
            const auto dates = dateKeys.constFind(it.key());
            show = it.value().contains(value.display()) || (dates != dateKeys.cend() && matchesDateFilter(value, dates.value(), date1904));
        }
        for (auto it = dateKeys.cbegin(); it != dateKeys.cend() && show; ++it) {
            if (!filter.values.contains(it.key()))
                show = matchesDateFilter(valueAt(it.key()), it.value(), date1904);
        }
        if (show) {
            for (const auto &condition : std::as_const(compiled)) {
                const auto value = valueAt(condition.column);
                const auto passes = [&](const Criterion &item) { return item.matches(value); };
                show = condition.all ? std::ranges::all_of(condition.criteria, passes)
                                     : std::ranges::any_of(condition.criteria, passes);
                if (!show)
                    break;
            }
        }
        if (!show)
            hidden.insert(row);
    }
    return hidden;
}

QList<ConditionalFormatStats> prepareConditionalFormats(const Sheet &sheet, const FormulaResults &results, int sheetIndex)
{
    using Kind = ConditionalFormat::Kind;
    QList<ConditionalFormatStats> prepared;
    for (const auto &rule : sheet.conditionalFormats) {
        auto &stats = prepared.emplaceBack();
        if (rule.kind != Kind::Duplicate && rule.kind != Kind::ColorScale)
            continue;
        QList<double> numbers;
        forEachCell(sheet, rule.range, [&](Address address, const Cell &cell) {
            const auto value = calculatedValue(cell, results, sheetIndex, address);
            if (rule.kind == Kind::Duplicate && value.type != Value::Blank)
                ++stats.counts[value.display().toCaseFolded()];
            else if (rule.kind == Kind::ColorScale && value.type == Value::Number)
                numbers.append(value.number);
        });
        if (!numbers.isEmpty()) {
            std::sort(numbers.begin(), numbers.end());
            stats.scale = std::array{numbers.first(),
                std::midpoint(numbers.at((numbers.size() - 1) / 2), numbers.at(numbers.size() / 2)), numbers.last()};
        }
    }
    return prepared;
}

ConditionalStyle conditionalStyleAt(const Workbook &book, const FormulaResults &results, int sheetIndex,
                                    Address address, const QList<ConditionalFormatStats> &stats)
{
    using Kind = ConditionalFormat::Kind;
    const auto &sheet = book.sheets.at(sheetIndex);
    const auto &rules = sheet.conditionalFormats;
    ConditionalStyle style;
    std::optional<Value> cellValue;
    for (qsizetype i = 0; i < rules.size() && i < stats.size(); ++i) {
        const auto &rule = rules.at(i);
        if (!rule.range.contains(address))
            continue;
        QColor fill = rule.fill;
        QColor foreground = rule.foreground;
        if (rule.kind == Kind::Expression) {
            const auto formula = shiftFormula(rule.formula, address.row - rule.range.first.row,
                                              address.column - rule.range.first.column);
            const auto value = calculateExpression(book, sheetIndex, formula, &results);
            if ((value.type != Value::Number && value.type != Value::Boolean) || value.number == 0)
                continue;
        } else {
            if (!cellValue)
                cellValue = calculatedValue(sheet.cell(address), results, sheetIndex, address);
            const auto &value = *cellValue;
            const auto &data = stats.at(i);
            if (value.type == Value::Blank)
                continue;
            if (rule.kind == Kind::ColorScale) {
                if (value.type != Value::Number || !data.scale)
                    continue;
                const auto [low, mid, high] = *data.scale;
                const bool threeColors = rule.middle.isValid();
                const bool lower = value.number <= mid;
                const auto first = !threeColors || lower ? low : mid;
                const auto last = threeColors && lower ? mid : high;
                const auto fraction = first == last ? 0.0
                    : qBound(0.0, (value.number / 2 - first / 2) / (last / 2 - first / 2), 1.0);
                fill = blend(!threeColors || lower ? rule.low : rule.middle,
                             threeColors && lower ? rule.middle : rule.high, fraction);
                foreground = QColor{};
            } else if (!matches(rule, value, data.counts)) {
                continue;
            }
        }
        if (!style.fill.isValid())
            style.fill = fill;
        if (!style.foreground.isValid())
            style.foreground = foreground;
        if (rule.stopIfTrue || (style.fill.isValid() && style.foreground.isValid()))
            break;
    }
    return style;
}

QList<Range> subtractRange(Range original, Range removed)
{
    if (!original.isValid() || !removed.isValid() || !original.intersects(removed))
        return {original};
    const int top = qMax(original.first.row, removed.first.row);
    const int bottom = qMin(original.last.row, removed.last.row);
    const int left = qMax(original.first.column, removed.first.column);
    const int right = qMin(original.last.column, removed.last.column);
    QList<Range> ranges{
        {original.first, {top - 1, original.last.column}},
        {{bottom + 1, original.first.column}, original.last},
        {{top, original.first.column}, {bottom, left - 1}},
        {{top, right + 1}, {bottom, original.last.column}}
    };
    ranges.removeIf([](Range range) { return !range.isValid(); });
    return ranges;
}

QList<ConditionalFormat> conditionsOutside(QList<ConditionalFormat> rules, const QList<Range> &areas)
{
    for (const auto &area : areas) {
        for (const auto &rule : std::exchange(rules, {})) {
            for (const auto &part : subtractRange(rule.range, area)) {
                auto copy = rule;
                copy.range = part;
                if (copy.kind == ConditionalFormat::Kind::Expression)
                    copy.formula = shiftFormula(copy.formula, part.first.row - rule.range.first.row,
                                                part.first.column - rule.range.first.column);
                rules.append(std::move(copy));
            }
        }
    }
    return rules;
}

QString adjustedDecimals(const QString &format, int amount)
{
    const auto kind = numberFormatKind(format);
    if (kind != NumberFormatKind::General && kind != NumberFormatKind::Numeric && kind != NumberFormatKind::Percent)
        return format;
    static const QRegularExpression decimals(u"\\.([0#?]+)"_s);
    static const QRegularExpression integer(u"[0#](?=[^0#]*$)"_s);
    auto sections = (kind == NumberFormatKind::General ? u"0"_s : format).split(u';');
    if (sections.first().contains(u'/'))
        return format;
    for (int i = 0; i < qMin(3, int(sections.size())); ++i) {
        auto &section = sections[i];
        const int endMantissa = int(section.indexOf(u"E", 0, Qt::CaseInsensitive));
        const auto head = endMantissa > 0 ? section.left(endMantissa) : section;
        const auto match = decimals.match(head);
        const int places = qBound(0, int(match.capturedLength(1)) + amount, 12);
        const auto replacement = places ? u'.' + QString(places, u'0') : QString{};
        if (match.hasMatch()) {
            section.replace(match.capturedStart(), match.capturedLength(), replacement);
        } else if (places) {
            const auto numeric = integer.match(head);
            if (numeric.hasMatch())
                section.insert(numeric.capturedEnd(), replacement);
        }
    }
    return sections.join(u';');
}

std::pair<QColor, QColor> tableColors(QStringView theme)
{
    if (theme == u"TableStyleMedium2") return {QColor(u"#245980"_s), QColor(u"#e2eff9"_s)};
    if (theme == u"TableStyleMedium5") return {QColor(u"#694981"_s), QColor(u"#efe6f5"_s)};
    return {QColor(u"#216752"_s), QColor(u"#e1f0e9"_s)};
}

}
