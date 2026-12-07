#pragma once

#include "formula/FormulaEngine.h"

namespace hump {

struct ConditionalStyle
{
    QColor fill;
    QColor foreground;
};

Range currentRegion(const Sheet &sheet, Address origin);
QSet<int> filteredRows(const Sheet &sheet, const FormulaResults &results, int sheetIndex);
QHash<CellKey, ConditionalStyle> conditionalStyles(const Sheet &sheet, const FormulaResults &results, int sheetIndex);
QList<Range> subtractRange(Range original, Range removed);
QList<ConditionalFormat> conditionsOutside(QList<ConditionalFormat> rules, const QList<Range> &areas);
QString adjustedDecimals(const QString &format, int amount);
std::pair<QColor, QColor> tableColors(QStringView theme);

}
