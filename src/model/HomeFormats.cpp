#include "model/HomeFormats.h"
#include "model/NumberFormat.h"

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
    while (region.size() <= 200'000) {
        const auto previous = region;
        const auto a = region.first;
        const auto b = region.last;
        if (a.row > 0 && hasValue(sheet, {{a.row - 1, a.column}, {a.row - 1, b.column}}))
            --region.first.row;
        if (b.row + 1 < MaxRows && hasValue(sheet, {{b.row + 1, a.column}, {b.row + 1, b.column}}))
            ++region.last.row;
        if (a.column > 0 && hasValue(sheet, {{region.first.row, a.column - 1}, {region.last.row, a.column - 1}}))
            --region.first.column;
        if (b.column + 1 < MaxColumns && hasValue(sheet, {{region.first.row, b.column + 1}, {region.last.row, b.column + 1}}))
            ++region.last.column;
        if (previous == region)
            break;
    }
    return region;
}

QSet<int> filteredRows(const Sheet &sheet, const FormulaResults &results, int sheetIndex)
{
    QSet<int> hidden;
    const auto &filter = sheet.filter;
    if (!filter.range.isValid() || filter.values.isEmpty())
        return hidden;
    for (int row = filter.range.first.row + 1; row <= filter.range.last.row; ++row) {
        for (auto it = filter.values.cbegin(); it != filter.values.cend(); ++it) {
            const Address at{row, it.key()};
            if (!it.value().contains(calculatedValue(sheet.cell(at), results, sheetIndex, at).display())) {
                hidden.insert(row);
                break;
            }
        }
    }
    return hidden;
}

QHash<CellKey, ConditionalStyle> conditionalStyles(const Sheet &sheet, const FormulaResults &results, int sheetIndex)
{
    QHash<CellKey, ConditionalStyle> styles;
    for (const auto &rule : sheet.conditionalFormats) {
        QList<std::pair<CellKey, Value>> entries;
        QList<double> numbers;
        QHash<QString, int> counts;
        forEachCell(sheet, rule.range, [&](Address address, const Cell &cell) {
            const auto value = calculatedValue(cell, results, sheetIndex, address);
            if (value.type == Value::Blank)
                return;
            if (rule.kind == ConditionalFormat::Kind::Duplicate)
                ++counts[value.display().toCaseFolded()];
            if (rule.kind == ConditionalFormat::Kind::ColorScale && value.type == Value::Number)
                numbers.append(value.number);
            entries.append({address.key(), value});
        });
        if (rule.kind == ConditionalFormat::Kind::ColorScale) {
            if (numbers.isEmpty())
                continue;
            std::sort(numbers.begin(), numbers.end());
            const auto low = numbers.first();
            const auto high = numbers.last();
            const auto mid = std::midpoint(numbers.at((numbers.size() - 1) / 2), numbers.at(numbers.size() / 2));
            for (const auto &[key, value] : entries) {
                if (value.type != Value::Number || styles.contains(key))
                    continue;
                const bool threeColors = rule.middle.isValid();
                const bool lower = value.number <= mid;
                const auto first = !threeColors || lower ? low : mid;
                const auto last = threeColors && lower ? mid : high;
                const auto fraction = first == last ? 0.0
                    : qBound(0.0, (value.number / 2 - first / 2) / (last / 2 - first / 2), 1.0);
                styles.insert(key, {blend(!threeColors || lower ? rule.low : rule.middle, threeColors && lower ? rule.middle : rule.high, fraction), {}});
            }
        } else {
            for (const auto &[key, value] : entries) {
                if (!styles.contains(key) && matches(rule, value, counts))
                    styles.insert(key, {rule.fill, rule.foreground});
            }
        }
    }
    return styles;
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
