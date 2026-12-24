#pragma once

#include "formula/FormulaEngine.h"
#include <array>

namespace hump {

struct ConditionalStyle
{
    QColor fill;
    QColor foreground;
};

Range currentRegion(const Sheet &sheet, Address origin);
QSet<int> filteredRows(const Sheet &sheet, const FormulaResults &results, int sheetIndex,
                       std::stop_token stop = {}, bool date1904 = false);
bool validDateFilterGroup(DateFilterGroup group);
QSet<int> dateFilterKeys(const QList<DateFilterGroup> &groups);
bool matchesDateFilter(const Value &value, const QSet<int> &keys, bool date1904);
struct ConditionalFormatStats
{
    QHash<QString, int> counts;
    std::optional<std::array<double, 3>> scale;
};

QList<ConditionalFormatStats> prepareConditionalFormats(const Sheet &sheet, const FormulaResults &results, int sheetIndex);
ConditionalStyle conditionalStyleAt(const Workbook &book, const FormulaResults &results, int sheetIndex,
                                    Address address, const QList<ConditionalFormatStats> &stats);
QList<Range> subtractRange(Range original, Range removed);
QList<ConditionalFormat> conditionsOutside(QList<ConditionalFormat> rules, const QList<Range> &areas);
QString adjustedDecimals(const QString &format, int amount);
std::pair<QColor, QColor> tableColors(QStringView theme);

}
