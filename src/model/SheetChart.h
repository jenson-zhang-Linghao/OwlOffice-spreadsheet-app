#pragma once

#include "model/Cell.h"
#include "model/CellAddress.h"

#include <QPoint>
#include <QSize>
#include <array>

namespace hump {

enum class ChartKind { Column, Bar, Line, Area, Pie, Doughnut, Scatter, Radar };

inline constexpr std::array ChartKinds{ChartKind::Column, ChartKind::Bar, ChartKind::Line, ChartKind::Area,
                                       ChartKind::Pie, ChartKind::Doughnut, ChartKind::Scatter, ChartKind::Radar};
inline constexpr int MaxChartCells = 50'000;
inline constexpr int MaxChartSeries = 64;

struct ChartReference
{
    QString sheet;
    Range range;
    bool operator==(const ChartReference &) const = default;
};

struct ChartBinding
{
    ChartReference title;
    ChartReference categories;
    ChartReference values;
    QString name;
    QList<Value> categoryCache;
    QList<Value> valueCache;
    bool operator==(const ChartBinding &) const = default;
};

struct SheetChart
{
    ChartKind kind = ChartKind::Column;
    QString title;
    Range source;
    bool seriesInRows = false;
    bool headers = true;
    bool categories = true;
    bool legend = true;
    Address anchor;
    QPoint offset;
    QSize size{440, 270};
    QList<ChartBinding> bindings;
    bool operator==(const SheetChart &) const = default;
};

}
