#include "model/ChartData.h"
#include "ui/UiLanguage.h"
#include "model/NumberFormat.h"
#include "formula/References.h"

#include <QRegularExpression>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

Address laneCell(Range range, bool rows, int lane, int point)
{
    return {range.first.row + (rows ? lane : point), range.first.column + (rows ? point : lane)};
}

QList<ChartBinding> rectangularBindings(const SheetChart &chart)
{
    QList<ChartBinding> bindings;
    if (!chartSourceValid(chart))
        return bindings;
    const auto &source = chart.source;
    const bool rows = chart.seriesInRows;
    const int lanes = rows ? source.last.row - source.first.row + 1 : source.last.column - source.first.column + 1;
    const int points = rows ? source.last.column - source.first.column + 1 : source.last.row - source.first.row + 1;
    const auto reference = [&](int lane, int from, int to) {
        return ChartReference{{}, {laneCell(source, rows, lane, from), laneCell(source, rows, lane, to)}};
    };
    for (int lane = int(chart.categories); lane < lanes; ++lane) {
        ChartBinding binding;
        if (chart.headers)
            binding.title = reference(lane, 0, 0);
        if (chart.categories)
            binding.categories = reference(0, int(chart.headers), points - 1);
        binding.values = reference(lane, int(chart.headers), points - 1);
        bindings.append(std::move(binding));
    }
    return bindings;
}

Value numeric(Value value)
{
    if (value.type == Value::Text) {
        bool ok = false;
        const auto number = value.text.trimmed().toDouble(&ok);
        if (ok)
            value = Value::numeric(number);
    }
    return value.type == Value::Number ? value : Value{};
}

}

QStringView chartKindName(ChartKind kind)
{
    switch (kind) {
    case ChartKind::Column: return uiTextView(u"柱形图");
    case ChartKind::Bar: return uiTextView(u"条形图");
    case ChartKind::Line: return uiTextView(u"折线图");
    case ChartKind::Area: return uiTextView(u"面积图");
    case ChartKind::Pie: return uiTextView(u"饼图");
    case ChartKind::Doughnut: return uiTextView(u"圆环图");
    case ChartKind::Scatter: return uiTextView(u"散点图");
    case ChartKind::Radar: return uiTextView(u"雷达图");
    }
    return {};
}

bool circularChart(ChartKind kind)
{
    return kind == ChartKind::Pie || kind == ChartKind::Doughnut;
}

QColor chartColor(int index)
{
    static const QColor colors[]{QColor(u"#20766b"_s), QColor(u"#4569a5"_s), QColor(u"#d2783c"_s), QColor(u"#805898"_s),
                                  QColor(u"#5d833e"_s), QColor(u"#c34b65"_s), QColor(u"#4387a0"_s), QColor(u"#a67b28"_s)};
    return colors[index % std::size(colors)];
}

QList<ChartBinding> chartBindings(const SheetChart &chart)
{
    return chart.bindings.isEmpty() ? rectangularBindings(chart) : chart.bindings;
}

ChartReference parseChartReference(QString text)
{
    text = text.trimmed();
    if (text.startsWith(u'='))
        text = text.sliced(1).trimmed();
    const auto span = referenceAt(text, 0);
    if (!span || span->start != 0 || span->end != text.size() || !span->first.workbook.isEmpty())
        return {};
    const auto first = span->first.address;
    const auto last = span->last.value_or(span->first);
    if (!last.workbook.isEmpty() || (last.qualified && last.sheet.compare(span->first.sheet, Qt::CaseInsensitive) != 0))
        return {};
    return {span->first.sheet, {{qMin(first.row, last.address.row), qMin(first.column, last.address.column)},
                               {qMax(first.row, last.address.row), qMax(first.column, last.address.column)}}};
}

ChartLabels chartLabels(const SheetChart &chart, const ChartBinding &binding)
{
    auto labels = binding.labels.value_or(chart.labels);
    labels.percent &= circularChart(chart.kind);
    return labels;
}

QString chartPointLabel(const ChartSeriesData &series, int index, ChartLabels labels, std::optional<double> percent)
{
    QStringList text;
    if (labels.series)
        text.append(series.name);
    if (labels.category)
        text.append(series.labels.value(index));
    if (labels.value)
        text.append(series.valueLabels.value(index));
    if (labels.percent && percent)
        text.append(QString::number(*percent * 100, 'g', 3) + u'%');
    return text.join(u", "_s);
}

bool chartSourceValid(const SheetChart &chart)
{
    const auto area = chart.source;
    if (!area.isValid() || area.size() > MaxChartCells)
        return false;
    const bool rows = chart.seriesInRows;
    const int lanes = (rows ? area.last.row - area.first.row : area.last.column - area.first.column) + 1 - int(chart.categories);
    const int points = (rows ? area.last.column - area.first.column : area.last.row - area.first.row) + 1 - int(chart.headers);
    return lanes > 0 && lanes <= MaxChartSeries && points > 0;
}

void guessChartSource(const Workbook &book, const FormulaResults &results, SheetChart &chart)
{
    const auto source = chart.source;
    if (!source.isValid() || source.size() > MaxChartCells)
        return;
    const auto &sheet = book.sheets.at(book.active);
    const bool rows = source.first.row == source.last.row && source.first.column != source.last.column;
    chart.seriesInRows = rows;
    const int lanes = rows ? source.last.row - source.first.row + 1 : source.last.column - source.first.column + 1;
    const int points = rows ? source.last.column - source.first.column + 1 : source.last.row - source.first.row + 1;
    const auto text = [&](int lane, int point) {
        const auto address = laneCell(source, rows, lane, point);
        const auto cell = sheet.cell(address);
        const auto value = calculatedValue(cell, results, book.active, address);
        return value.type == Value::Text && !value.text.trimmed().isEmpty() && numeric(value).type != Value::Number;
    };
    chart.categories = lanes > 1 && chart.kind == ChartKind::Scatter;
    for (int point = 1; lanes > 1 && !chart.categories && point < points; ++point)
        chart.categories = text(0, point);
    chart.headers = points > 1 && text(int(chart.categories), 0);
}

ChartKind recommendedChart(const ChartData &data)
{
    if (!data.isEmpty()) {
        const auto &labels = data.first().labels;
        static const QRegularExpression date(u"[0-9](年|月|[-/])"_s);
        if (labels.size() > 2 && std::ranges::all_of(labels, [](const QString &label) { return date.match(label).hasMatch(); }))
            return ChartKind::Line;
        if (std::ranges::any_of(labels, [](const QString &label) { return label.size() > 12; }))
            return ChartKind::Bar;
    }
    return ChartKind::Column;
}

ChartData resolveChartData(const Workbook &book, const FormulaResults &results, int sheetIndex, const SheetChart &chart)
{
    ChartData data;
    const auto bindings = chartBindings(chart);
    const auto cells = [&](const ChartReference &ref, const QList<Value> &fallback, bool display) {
        const int target = ref.sheet.isEmpty() ? sheetIndex : book.sheetIndex(ref.sheet);
        if (!ref.range.isValid() || ref.range.size() > MaxChartCells || target < 0 || target >= book.sheets.size())
            return fallback;
        QList<Value> values;
        const auto &sheet = book.sheets.at(target);
        for (int row = ref.range.first.row; row <= ref.range.last.row; ++row) {
            for (int column = ref.range.first.column; column <= ref.range.last.column; ++column) {
                const Address at{row, column};
                const auto cell = sheet.cell(at);
                const auto value = calculatedValue(cell, results, target, at);
                const auto &style = book.style(cell.style);
                values.append(display ? Value::string(displayValue(value, style, book.date1904))
                    : numberFormatKind(style.numberFormat) == NumberFormatKind::Text && value.type == Value::Text ? Value{} : value);
            }
        }
        return values;
    };
    for (const auto &binding : bindings) {
        ChartSeriesData series;
        series.binding = binding;
        series.values = cells(binding.values, binding.valueCache, false);
        for (auto &value : series.values)
            value = numeric(value);
        if (series.values.isEmpty())
            continue;
        const auto title = cells(binding.title, {}, true).value(0).display();
        series.name = !title.isEmpty() ? title : !binding.name.isEmpty() ? binding.name : uiText(u"系列 %1").arg(data.size() + 1);
        series.categories = cells(binding.categories, binding.categoryCache, false);
        const auto labels = cells(binding.categories, binding.categoryCache, true);
        const auto valueLabels = cells(binding.values, binding.valueCache, true);
        for (int i = 0; i < series.values.size(); ++i) {
            const auto label = labels.value(i).display();
            series.labels.append(label.isEmpty() ? QString::number(i + 1) : label);
            auto formatted = valueLabels.value(i).display();
            series.valueLabels.append(formatted.isEmpty() ? series.values.at(i).display() : std::move(formatted));
        }
        if (chart.kind == ChartKind::Scatter) {
            for (auto &x : series.categories)
                x = numeric(x);
            if (std::ranges::none_of(series.categories, [](const Value &x) { return x.type == Value::Number; })) {
                series.categories.clear();
                for (int i = 0; i < series.values.size(); ++i)
                    series.categories.append(Value::numeric(i + 1));
            }
        }
        data.append(std::move(series));
    }
    if (circularChart(chart.kind) && !data.isEmpty()) {
        auto series = std::move(data.first());
        for (auto &value : series.values) {
            if (value.number <= 0)
                value = {};
        }
        return {std::move(series)};
    }
    return data;
}

bool plottableChartData(const ChartData &data, ChartKind kind)
{
    for (const auto &series : data) {
        for (int index = 0; index < series.values.size(); ++index) {
            if (series.values.at(index).type == Value::Number
                && (kind != ChartKind::Scatter || series.categories.value(index).type == Value::Number))
                return true;
        }
    }
    return false;
}

}
