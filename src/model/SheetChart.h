#pragma once

#include "model/Cell.h"
#include "model/CellAddress.h"

#include <QPoint>
#include <QSize>
#include <array>
#include <optional>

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

struct ChartAxis
{
    QString title;
    std::optional<double> minimum;
    std::optional<double> maximum;
    bool visible = true;
    bool reversed = false;
    bool gridLines = false;
    bool operator==(const ChartAxis &) const = default;
};

enum class ChartLabelPosition { Automatic, Center, InsideBase, InsideEnd, OutsideEnd, Above, Below, Left, Right, BestFit };

struct ChartLabels
{
    bool value = false;
    bool category = false;
    bool series = false;
    bool percent = false;
    ChartLabelPosition position = ChartLabelPosition::Automatic;
    bool any() const { return value || category || series || percent; }
    bool operator==(const ChartLabels &) const = default;
};

struct ChartBinding
{
    ChartReference title;
    ChartReference categories;
    ChartReference values;
    QString name;
    QList<Value> categoryCache;
    QList<Value> valueCache;
    std::optional<ChartLabels> labels;
    bool line = false;
    bool secondary = false;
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
    ChartAxis categoryAxis;
    ChartAxis valueAxis{{}, {}, {}, true, false, true};
    ChartAxis secondaryAxis;
    ChartLabels labels;
    bool operator==(const SheetChart &) const = default;
};

}
