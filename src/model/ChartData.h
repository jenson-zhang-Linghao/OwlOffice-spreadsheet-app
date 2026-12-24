#pragma once

#include "formula/FormulaEngine.h"

namespace hump {

struct ChartSeriesData
{
    ChartBinding binding;
    QString name;
    QStringList labels;
    QList<Value> categories;
    QList<Value> values;
    QStringList valueLabels;
};

using ChartData = QList<ChartSeriesData>;

QStringView chartKindName(ChartKind kind);
bool circularChart(ChartKind kind);
QColor chartColor(int index);
QList<ChartBinding> chartBindings(const SheetChart &chart);
ChartReference parseChartReference(QString text);
ChartLabels chartLabels(const SheetChart &chart, const ChartBinding &binding);
QString chartPointLabel(const ChartSeriesData &series, int index, ChartLabels labels, std::optional<double> percent = {});
bool chartSourceValid(const SheetChart &chart);
void guessChartSource(const Workbook &book, const FormulaResults &results, SheetChart &chart);
ChartKind recommendedChart(const ChartData &data);
ChartData resolveChartData(const Workbook &book, const FormulaResults &results, int sheet, const SheetChart &chart);
bool plottableChartData(const ChartData &data, ChartKind kind);

}
