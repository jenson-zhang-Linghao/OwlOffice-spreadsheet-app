#include "model/Sheet.h"
#include "formula/References.h"

#include <algorithm>
#include <utility>

namespace hump {
namespace {

int coordinate(Address address, Sheet::Axis axis)
{
    return axis == Sheet::Axis::Row ? address.row : address.column;
}

int &coordinateOn(Address &address, Sheet::Axis axis)
{
    return axis == Sheet::Axis::Row ? address.row : address.column;
}

int axisLimit(Sheet::Axis axis)
{
    return axis == Sheet::Axis::Row ? MaxRows : MaxColumns;
}

struct Shift
{
    int first;
    int delta;

    int index(int from) const
    {
        if (from < first)
            return from;
        return delta < 0 && from < first - delta ? -1 : from + delta;
    }

    bool removes(int from) const { return index(from) < 0; }
};

QMap<int, int> shiftedSections(const QMap<int, int> &original, Shift shift)
{
    QMap<int, int> result;
    for (auto it = original.cbegin(); it != original.cend(); ++it) {
        const auto destination = shift.index(it.key());
        if (destination >= 0)
            result.insert(destination, it.value());
    }
    return result;
}

QSet<int> shiftedSections(const QSet<int> &original, Shift shift)
{
    QSet<int> result;
    for (const int index : original) {
        const auto destination = shift.index(index);
        if (destination >= 0)
            result.insert(destination);
    }
    return result;
}

}

Sheet::Sheet(QString name) : name(std::move(name))
{
}

int Sheet::inheritedStyle(Address address) const
{
    return rowStyles.value(address.row, columnStyles.value(address.column));
}

Cell Sheet::cell(Address address) const
{
    if (!address.isValid())
        return {};
    const auto it = m_cells.constFind(address.key());
    if (it != m_cells.cend())
        return it.value();
    Cell result;
    result.style = inheritedStyle(address);
    return result;
}

void Sheet::setCell(Address address, Cell value)
{
    if (!address.isValid())
        return;
    if (value.formula.isEmpty())
        value.savedResult = {};
    if (!value.hasContent() && value.note.isEmpty() && value.comments.isEmpty() && value.style == inheritedStyle(address)) {
        m_cells.remove(address.key());
    } else {
        m_cells.insert(address.key(), std::move(value));
    }
}

const Range *Sheet::mergeAt(Address address) const
{
    const auto merge = std::find_if(m_merges.cbegin(), m_merges.cend(), [address](Range range) {
        return range.contains(address);
    });
    return merge == m_merges.cend() ? nullptr : &*merge;
}

bool Sheet::intersectsMerge(Range range) const
{
    return range.isValid() && std::any_of(m_merges.cbegin(), m_merges.cend(), [range](Range merge) {
        return merge.intersects(range);
    });
}

Range Sheet::expandThroughMerges(Range range) const
{
    if (!range.isValid())
        return {};
    Range previous;
    do {
        previous = range;
        for (const auto &merge : m_merges) {
            if (merge.intersects(range)) {
                range.first = {qMin(range.first.row, merge.first.row), qMin(range.first.column, merge.first.column)};
                range.last = {qMax(range.last.row, merge.last.row), qMax(range.last.column, merge.last.column)};
            }
        }
    } while (range != previous);
    return range;
}

bool Sheet::addMerge(Range range)
{
    if (range.size() < 2 || intersectsMerge(range))
        return false;
    m_merges.append(range);
    return true;
}

Sheet::MergeResult Sheet::mergeCells(Range range)
{
    if (range.size() < 2)
        return MergeResult::InvalidRange;
    if (intersectsMerge(range))
        return MergeResult::Overlap;
    bool occupied = false;
    forEachCell(*this, range, [&](Address address, const Cell &cell) {
        occupied |= address != range.first && cell.hasContent();
    });
    if (occupied)
        return MergeResult::Occupied;
    m_merges.append(range);
    return MergeResult::Merged;
}

bool Sheet::unmerge(Range range)
{
    return range.isValid() && m_merges.removeIf([range](Range merge) { return merge.intersects(range); });
}

Address Sheet::anchor(Address address) const
{
    const auto *merge = mergeAt(address);
    return merge ? merge->first : address;
}

Range Sheet::usedRange() const
{
    Range bounds;
    const auto extend = [&bounds](Address address) {
        if (!bounds.isValid()) {
            bounds = {address, address};
            return;
        }
        bounds.first = {qMin(bounds.first.row, address.row), qMin(bounds.first.column, address.column)};
        bounds.last = {qMax(bounds.last.row, address.row), qMax(bounds.last.column, address.column)};
    };
    for (auto it = m_cells.cbegin(); it != m_cells.cend(); ++it)
        extend(Address::fromKey(it.key()));
    for (const auto &merge : m_merges) {
        extend(merge.first);
        extend(merge.last);
    }
    for (const auto &table : tables) {
        extend(table.range.first);
        extend(table.range.last);
    }
    return bounds;
}

Sheet::ShiftResult Sheet::shift(Axis axis, int first, int delta)
{
    const int limit = axisLimit(axis);
    if (first < 0 || first >= limit || delta == 0 || delta >= limit || delta <= -limit
        || (delta < 0 && first > limit + delta))
        return ShiftResult::InvalidRange;

    auto &sizes = axis == Axis::Row ? rowHeights : columnWidths;
    auto &styles = axis == Axis::Row ? rowStyles : columnStyles;
    auto &hidden = axis == Axis::Row ? hiddenRows : hiddenColumns;
    if (delta > 0) {
        const int edge = limit - delta;
        const auto tail = coordinate(usedRange().last, axis);
        const bool dropsHidden = std::any_of(hidden.cbegin(), hidden.cend(), [edge](int i) { return i >= edge; });
        const bool dropsPicture = std::any_of(pictures.cbegin(), pictures.cend(), [axis, edge](const SheetPicture &picture) {
            return coordinate(picture.anchor, axis) >= edge;
        });
        const bool dropsChart = std::ranges::any_of(charts, [axis, edge](const SheetChart &chart) {
            return coordinate(chart.anchor, axis) >= edge;
        });
        if (first > edge)
            return ShiftResult::InvalidRange;
        if (tail >= edge || (!sizes.isEmpty() && sizes.lastKey() >= edge)
            || (!styles.isEmpty() && styles.lastKey() >= edge) || dropsHidden || dropsPicture || dropsChart)
            return ShiftResult::WouldOverflow;
    }

    const Shift shift{first, delta};
    const auto previous = std::exchange(m_cells, {});
    for (auto it = previous.cbegin(); it != previous.cend(); ++it) {
        auto address = Address::fromKey(it.key());
        auto &index = coordinateOn(address, axis);
        index = shift.index(index);
        if (index >= 0)
            m_cells.insert(address.key(), it.value());
    }

    // Read any merged anchor from the old layout before moving row and column styles.
    QList<std::pair<Address, Cell>> anchors;
    const auto merges = std::exchange(m_merges, {});
    for (auto range : merges) {
        const auto originalAnchor = range.first;
        auto &start = coordinateOn(range.first, axis);
        auto &end = coordinateOn(range.last, axis);
        const bool startRemoved = shift.removes(start);
        const bool endRemoved = shift.removes(end);
        if (startRemoved && endRemoved)
            continue;
        start = startRemoved ? first : shift.index(start);
        end = endRemoved ? first - 1 : shift.index(end);
        if (startRemoved && range.isValid()) {
            auto stored = previous.constFind(originalAnchor.key());
            Cell anchor;
            if (stored != previous.cend())
                anchor = stored.value();
            else
                anchor.style = inheritedStyle(originalAnchor);
            anchors.append({range.first, std::move(anchor)});
        }
        if (range.size() > 1)
            m_merges.append(range);
    }
    sizes = shiftedSections(sizes, shift);
    styles = shiftedSections(styles, shift);
    hidden = shiftedSections(hidden, shift);
    for (auto &anchor : anchors)
        setCell(anchor.first, std::move(anchor.second));

    const auto moveRange = [&](Range range) {
        if (!range.isValid())
            return Range{};
        auto &a = coordinateOn(range.first, axis);
        auto &b = coordinateOn(range.last, axis);
        if (shift.removes(a) && shift.removes(b))
            return Range{};
        a = shift.removes(a) ? first : shift.index(a);
        b = shift.removes(b) ? first - 1 : qMin(limit - 1, shift.index(b));
        return range.isValid() ? range : Range{};
    };
    const auto rebaseDeletedAnchor = [&](QString &formula, Address anchor) {
        const auto start = coordinate(anchor, axis);
        if (shift.removes(start)) {
            const int offset = first - delta - start;
            formula = shiftFormula(formula, axis == Axis::Row ? offset : 0, axis == Axis::Column ? offset : 0);
        }
    };
    for (auto &rule : conditionalFormats) {
        const auto anchor = rule.range.first;
        rule.range = moveRange(rule.range);
        if (rule.range.isValid() && rule.kind == ConditionalFormat::Kind::Expression)
            rebaseDeletedAnchor(rule.formula, anchor);
    }
    conditionalFormats.removeIf([](const ConditionalFormat &rule) { return !rule.range.isValid(); });
    for (auto &rule : validations) {
        const auto anchor = rule.range.first;
        rule.range = moveRange(rule.range);
        if (rule.range.isValid()) {
            rebaseDeletedAnchor(rule.first, anchor);
            rebaseDeletedAnchor(rule.second, anchor);
        }
    }
    validations.removeIf([](const DataValidation &rule) { return !rule.range.isValid(); });
    for (auto &table : tables)
        table.range = moveRange(table.range);
    tables.removeIf([](const StyledTable &table) { return !table.range.isValid(); });
    for (auto &picture : pictures) {
        auto &index = coordinateOn(picture.anchor, axis);
        index = shift.index(index);
    }
    pictures.removeIf([](const SheetPicture &picture) { return !picture.anchor.isValid(); });
    for (auto &chart : charts) {
        auto &index = coordinateOn(chart.anchor, axis);
        index = qBound(0, shift.removes(index) ? first : shift.index(index), limit - 1);
        chart.source = moveRange(chart.source);
    }
    for (auto &area : print.areas)
        area = moveRange(area);
    print.areas.removeIf([](Range range) { return !range.isValid(); });
    for (auto &title : print.titles) {
        if (title.rows == (axis == Axis::Row))
            title.range = moveRange(title.range);
    }
    print.titles.removeIf([](const SheetPrintTitle &title) { return !title.range.isValid(); });
    auto &parallelBreaks = axis == Axis::Row ? print.rowBreaks : print.columnBreaks;
    auto &perpendicularBreaks = axis == Axis::Row ? print.columnBreaks : print.rowBreaks;
    for (auto &entry : parallelBreaks)
        entry.index = shift.removes(entry.index) ? first : shift.index(entry.index);
    parallelBreaks.removeIf([limit](const SheetPrintBreak &entry) { return entry.index <= 0 || entry.index >= limit; });
    std::stable_sort(parallelBreaks.begin(), parallelBreaks.end(), [](const auto &a, const auto &b) { return a.index < b.index; });
    parallelBreaks.erase(std::unique(parallelBreaks.begin(), parallelBreaks.end()), parallelBreaks.end());
    for (auto &entry : perpendicularBreaks) {
        if (entry.first == 0 && entry.last == limit - 1)
            continue;
        const bool bothRemoved = shift.removes(entry.first) && shift.removes(entry.last);
        entry.first = bothRemoved ? -1 : shift.removes(entry.first) ? first : shift.index(entry.first);
        entry.last = shift.removes(entry.last) ? first - 1 : qMin(limit - 1, shift.index(entry.last));
    }
    perpendicularBreaks.removeIf([](const SheetPrintBreak &entry) { return entry.first < 0 || entry.last < entry.first; });
    filter.range = moveRange(filter.range);
    if (!filter.range.isValid()) {
        filter = {};
    } else if (axis == Axis::Column) {
        const auto moveColumns = [&](auto &columns) {
            auto moved = columns;
            moved.clear();
            for (auto it = columns.cbegin(); it != columns.cend(); ++it) {
                const auto to = shift.index(it.key());
                if (!shift.removes(it.key()) && to >= filter.range.first.column && to <= filter.range.last.column)
                    moved.insert(to, it.value());
            }
            columns = std::move(moved);
        };
        moveColumns(filter.values);
        moveColumns(filter.conditions);
        moveColumns(filter.dates);
    }
    auto &split = coordinateOn(freeze, axis);
    if (first < split)
        split = qBound(0, shift.removes(split) ? first : shift.index(split), limit - 1);
    return ShiftResult::Changed;
}

Sheet::VisibilityResult Sheet::setHidden(Axis axis, int first, int last, bool hide)
{
    const int limit = axisLimit(axis);
    if (first < 0 || first > last || last >= limit)
        return VisibilityResult::InvalidRange;
    auto &current = axis == Axis::Row ? hiddenRows : hiddenColumns;
    if (!hide)
        return current.removeIf([first, last](int index) { return index >= first && index <= last; })
            ? VisibilityResult::Changed : VisibilityResult::Unchanged;

    const auto outside = std::count_if(current.cbegin(), current.cend(), [first, last](int index) {
        return index < first || index > last;
    });
    if (outside + last - first + 1 >= limit)
        return VisibilityResult::WouldHideAll;
    const auto previousSize = current.size();
    for (int index = first; index <= last; ++index)
        current.insert(index);
    return current.size() != previousSize ? VisibilityResult::Changed : VisibilityResult::Unchanged;
}

}
