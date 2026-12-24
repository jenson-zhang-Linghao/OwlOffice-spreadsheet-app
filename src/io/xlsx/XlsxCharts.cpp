#include "io/xlsx/XlsxCharts.h"
#include "formula/References.h"
#include "io/xlsx/XlsxText.h"

#include <QDomDocument>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump::xlsx {
namespace {

constexpr auto ArtNs = u"http://schemas.openxmlformats.org/drawingml/2006/main";

QDomElement child(const QDomElement &parent, QStringView name)
{
    for (auto element = parent.firstChildElement(); !element.isNull(); element = element.nextSiblingElement()) {
        if (element.localName() == name)
            return element;
    }
    return {};
}

QString val(const QDomElement &parent, QStringView name)
{
    return child(parent, name).attribute(u"val"_s);
}

QString tag(ChartKind kind)
{
    switch (kind) {
    case ChartKind::Column:
    case ChartKind::Bar: return u"barChart"_s;
    case ChartKind::Line: return u"lineChart"_s;
    case ChartKind::Area: return u"areaChart"_s;
    case ChartKind::Pie: return u"pieChart"_s;
    case ChartKind::Doughnut: return u"doughnutChart"_s;
    case ChartKind::Scatter: return u"scatterChart"_s;
    case ChartKind::Radar: return u"radarChart"_s;
    }
    return {};
}

void attributeElement(QXmlStreamWriter &xml, const QString &name, QStringView value)
{
    xml.writeEmptyElement(u"c:"_s + name);
    xml.writeAttribute(u"val"_s, value);
}

QString a1(Address address)
{
    return u'$' + columnName(address.column) + u'$' + QString::number(address.row + 1);
}

QString chartFormula(const ChartReference &ref, const QString &owner)
{
    auto sheet = ref.sheet.isEmpty() ? owner : ref.sheet;
    auto text = u'\'' + sheet.replace(u"'"_s, u"''"_s) + u"'!"_s + a1(ref.range.first);
    if (ref.range.first != ref.range.last)
        text += u':' + a1(ref.range.last);
    return text;
}

void writeCache(QXmlStreamWriter &xml, const QList<Value> &values, bool numeric)
{
    if (numeric)
        xml.writeTextElement(u"c:formatCode"_s, u"General"_s);
    attributeElement(xml, u"ptCount"_s, QString::number(values.size()));
    for (int index = 0; index < values.size(); ++index) {
        const auto &value = values.at(index);
        if (value.type == Value::Blank)
            continue;
        xml.writeStartElement(u"c:pt"_s);
        xml.writeAttribute(u"idx"_s, QString::number(index));
        xml.writeTextElement(u"c:v"_s, numeric ? QString::number(value.number, 'g', 17) : encodeExcelText(value.display()));
        xml.writeEndElement();
    }
}

void writeSeriesValues(QXmlStreamWriter &xml, const ChartReference &ref, const QString &owner,
                       const QList<Value> &values, bool numeric)
{
    const auto prefix = numeric ? u"c:num"_s : u"c:str"_s;
    if (ref.range.isValid()) {
        xml.writeStartElement(prefix + u"Ref");
        xml.writeTextElement(u"c:f"_s, chartFormula(ref, owner));
        xml.writeStartElement(prefix + u"Cache");
        writeCache(xml, values, numeric);
        xml.writeEndElement();
    } else {
        xml.writeStartElement(prefix + u"Lit");
        writeCache(xml, values, numeric);
    }
    xml.writeEndElement();
}

void solidFill(QXmlStreamWriter &xml, const QColor &color)
{
    xml.writeStartElement(u"a:solidFill"_s);
    xml.writeEmptyElement(u"a:srgbClr"_s);
    xml.writeAttribute(u"val"_s, color.name().sliced(1).toUpper());
    xml.writeEndElement();
}

// The order matches ChartLabelPosition.
constexpr std::array<QStringView, 10> LabelPositions{u"", u"ctr", u"inBase", u"inEnd", u"outEnd", u"t", u"b", u"l", u"r", u"bestFit"};

void writeLabels(QXmlStreamWriter &xml, ChartLabels labels)
{
    xml.writeStartElement(u"c:dLbls"_s);
    if (labels.position != ChartLabelPosition::Automatic)
        attributeElement(xml, u"dLblPos"_s, LabelPositions.at(size_t(labels.position)));
    attributeElement(xml, u"showLegendKey"_s, u"0");
    attributeElement(xml, u"showVal"_s, labels.value ? u"1" : u"0");
    attributeElement(xml, u"showCatName"_s, labels.category ? u"1" : u"0");
    attributeElement(xml, u"showSerName"_s, labels.series ? u"1" : u"0");
    attributeElement(xml, u"showPercent"_s, labels.percent ? u"1" : u"0");
    xml.writeEndElement();
}

bool enabled(const QDomElement &node, QStringView field)
{
    const auto element = child(node, field);
    if (element.isNull())
        return false;
    const auto value = element.attribute(u"val"_s, u"1"_s);
    return value == u"1" || value == u"true";
}

ChartLabels readLabels(const QDomElement &node, bool &advanced, ChartLabels defaults = {})
{
    if (node.isNull())
        return defaults;
    if (enabled(node, u"delete"))
        return {};
    const auto numberFormat = child(node, u"numFmt").attribute(u"formatCode"_s);
    const auto separator = child(node, u"separator").text();
    advanced |= !child(node, u"dLbl").isNull() || enabled(node, u"showLegendKey") || enabled(node, u"showBubbleSize")
        || (!numberFormat.isEmpty() && numberFormat != u"General")
        || (!separator.isEmpty() && separator != u", ");
    auto position = defaults.position;
    if (const auto raw = val(node, u"dLblPos"); !raw.isEmpty()) {
        const auto item = std::ranges::find(LabelPositions, raw);
        if (item != LabelPositions.end())
            position = ChartLabelPosition(item - LabelPositions.begin());
        else
            advanced = true;
    }
    const auto read = [&](QStringView key, bool fallback) {
        return child(node, key).isNull() ? fallback : enabled(node, key);
    };
    return {read(u"showVal", defaults.value), read(u"showCatName", defaults.category),
            read(u"showSerName", defaults.series), read(u"showPercent", defaults.percent), position};
}

void writeSeries(QXmlStreamWriter &xml, const QString &owner, ChartKind kind, const ChartSeriesData &series, int index)
{
    xml.writeStartElement(u"c:ser"_s);
    attributeElement(xml, u"idx"_s, QString::number(index));
    attributeElement(xml, u"order"_s, QString::number(index));
    xml.writeStartElement(u"c:tx"_s);
    if (series.binding.title.range.isValid())
        writeSeriesValues(xml, series.binding.title, owner, {Value::string(series.name)}, false);
    else
        xml.writeTextElement(u"c:v"_s, encodeExcelText(series.name));
    xml.writeEndElement();
    if (!circularChart(kind) && kind != ChartKind::Scatter) {
        const bool line = kind == ChartKind::Line || kind == ChartKind::Radar;
        xml.writeStartElement(u"c:spPr"_s);
        if (line)
            xml.writeStartElement(u"a:ln"_s);
        solidFill(xml, chartColor(index));
        if (line)
            xml.writeEndElement();
        xml.writeEndElement();
    }
    if (kind == ChartKind::Line || kind == ChartKind::Radar || kind == ChartKind::Scatter) {
        xml.writeStartElement(u"c:marker"_s);
        attributeElement(xml, u"symbol"_s, u"circle");
        attributeElement(xml, u"size"_s, u"5");
        xml.writeStartElement(u"c:spPr"_s);
        solidFill(xml, chartColor(index));
        xml.writeEndElement();
        xml.writeEndElement();
    }
    if (series.binding.labels) {
        auto labels = *series.binding.labels;
        labels.percent &= circularChart(kind);
        writeLabels(xml, labels);
    }
    if (kind == ChartKind::Scatter) {
        xml.writeStartElement(u"c:xVal"_s);
        writeSeriesValues(xml, series.binding.categories, owner, series.categories, true);
    } else {
        QList<Value> labels;
        for (const auto &label : series.labels)
            labels.append(Value::string(label));
        xml.writeStartElement(u"c:cat"_s);
        writeSeriesValues(xml, series.binding.categories, owner, labels, false);
    }
    xml.writeEndElement();
    xml.writeStartElement(kind == ChartKind::Scatter ? u"c:yVal"_s : u"c:val"_s);
    writeSeriesValues(xml, series.binding.values, owner, series.values, true);
    xml.writeEndElement();
    xml.writeEndElement();
}

void writeTitle(QXmlStreamWriter &xml, const QString &title);

void writeAxis(QXmlStreamWriter &xml, const ChartAxis &axis, bool numeric, bool category, ChartKind kind,
               int id, int crossId, bool secondary = false)
{
    const bool bar = kind == ChartKind::Bar;
    xml.writeStartElement(numeric ? u"c:valAx"_s : u"c:catAx"_s);
    attributeElement(xml, u"axId"_s, QString::number(id));
    xml.writeStartElement(u"c:scaling"_s);
    attributeElement(xml, u"orientation"_s, axis.reversed != (bar && category) ? u"maxMin" : u"minMax");
    if (numeric && axis.maximum)
        attributeElement(xml, u"max"_s, QString::number(*axis.maximum, 'g', 17));
    if (numeric && axis.minimum)
        attributeElement(xml, u"min"_s, QString::number(*axis.minimum, 'g', 17));
    xml.writeEndElement();
    attributeElement(xml, u"delete"_s, axis.visible ? u"0" : u"1");
    attributeElement(xml, u"axPos"_s, secondary && !category ? u"r" : category == bar ? u"l" : u"b");
    if (axis.gridLines)
        xml.writeEmptyElement(u"c:majorGridlines"_s);
    if (!axis.title.isEmpty())
        writeTitle(xml, axis.title);
    if (numeric) {
        xml.writeEmptyElement(u"c:numFmt"_s);
        xml.writeAttribute(u"formatCode"_s, u"General");
        xml.writeAttribute(u"sourceLinked"_s, u"1");
    }
    attributeElement(xml, u"tickLblPos"_s, u"nextTo");
    attributeElement(xml, u"crossAx"_s, QString::number(crossId));
    attributeElement(xml, u"crosses"_s, secondary && !category ? u"max" : u"autoZero");
    if (numeric && kind != ChartKind::Scatter) {
        attributeElement(xml, u"crossBetween"_s, u"between");
    } else if (!numeric) {
        attributeElement(xml, u"auto"_s, u"1");
        attributeElement(xml, u"lblAlgn"_s, u"ctr");
        attributeElement(xml, u"lblOffset"_s, u"100");
    }
    xml.writeEndElement();
}

void writeTitle(QXmlStreamWriter &xml, const QString &title)
{
    xml.writeStartElement(u"c:title"_s);
    xml.writeStartElement(u"c:tx"_s);
    xml.writeStartElement(u"c:rich"_s);
    xml.writeEmptyElement(u"a:bodyPr"_s);
    xml.writeEmptyElement(u"a:lstStyle"_s);
    xml.writeStartElement(u"a:p"_s);
    xml.writeStartElement(u"a:r"_s);
    xml.writeTextElement(u"a:t"_s, encodeExcelText(title));
    for (int depth = 0; depth < 5; ++depth)
        xml.writeEndElement();
}

QString readTitle(const QDomElement &shape)
{
    const auto title = child(child(shape, u"title"), u"tx");
    const auto runs = title.elementsByTagNameNS(QStringView(ArtNs).toString(), u"t"_s);
    QString text;
    for (int i = 0; i < runs.size(); ++i)
        text += decodeExcelText(runs.at(i).toElement().text());
    return text.isEmpty() ? decodeExcelText(child(title, u"v").text()) : text;
}

ChartAxis readAxis(const QDomElement &node, bool defaultReverse, bool &advanced)
{
    const auto scale = child(node, u"scaling");
    const auto bound = [&](QStringView name) -> std::optional<double> {
        const auto raw = val(scale, name);
        if (raw.isEmpty())
            return {};
        bool ok = false;
        const auto number = raw.toDouble(&ok);
        if (ok && std::isfinite(number))
            return number;
        advanced = true;
        return {};
    };
    ChartAxis axis{readTitle(node), bound(u"min"), bound(u"max"), !enabled(node, u"delete"),
                   (val(scale, u"orientation") == u"maxMin") != defaultReverse,
                   !child(node, u"majorGridlines").isNull()};
    advanced |= !child(scale, u"logBase").isNull() || node.localName() == u"dateAx"
        || !child(node, u"minorGridlines").isNull() || !child(node, u"majorUnit").isNull()
        || !child(node, u"minorUnit").isNull();
    if (axis.minimum && axis.maximum && *axis.minimum >= *axis.maximum) {
        axis.minimum.reset();
        axis.maximum.reset();
        advanced = true;
    }
    return axis;
}

QList<Value> readCache(const QDomElement &nodes, bool numeric)
{
    QList<Value> values;
    bool valid = false;
    const int points = val(nodes, u"ptCount").toInt(&valid);
    if (valid && points > 0 && points <= MaxChartCells)
        values.resize(points);
    for (auto p = nodes.firstChildElement(); !p.isNull(); p = p.nextSiblingElement()) {
        if (p.localName() != u"pt")
            continue;
        bool ok = false;
        const int index = p.attribute(u"idx"_s).toInt(&ok);
        if (!ok || index < 0 || index >= MaxChartCells)
            continue;
        const auto v = child(p, u"v").text();
        if (index >= values.size())
            values.resize(index + 1);
        if (numeric) {
            const auto number = v.toDouble(&ok);
            if (ok)
                values[index] = Value::numeric(number);
        } else {
            values[index] = Value::string(decodeExcelText(v));
        }
    }
    return values;
}

void readSeriesSource(const QDomElement &parent, ChartReference &ref, QList<Value> &fallback, bool &advanced)
{
    const auto node = parent.firstChildElement();
    const auto type = node.localName();
    if (type == u"numRef" || type == u"strRef") {
        ref = parseChartReference(child(node, u"f").text());
        advanced |= !ref.range.isValid() || ref.range.size() > MaxChartCells;
        const bool numbers = type == u"numRef";
        fallback = readCache(child(node, numbers ? u"numCache" : u"strCache"), numbers);
    } else if (type == u"numLit" || type == u"strLit") {
        fallback = readCache(node, type == u"numLit");
    } else if (!node.isNull() && type != u"v") {
        advanced = true;
    }
}

}

QByteArray writeChart(const Workbook &book, const FormulaResults &results, int sheet, const SheetChart &chart)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"c:chartSpace"_s);
    xml.writeNamespace(ChartNs, u"c");
    xml.writeNamespace(ArtNs, u"a");
    attributeElement(xml, u"lang"_s, u"zh-CN");
    xml.writeStartElement(u"c:chart"_s);
    if (!chart.title.isEmpty())
        writeTitle(xml, chart.title);
    attributeElement(xml, u"autoTitleDeleted"_s, chart.title.isEmpty() ? u"1" : u"0");
    xml.writeStartElement(u"c:plotArea"_s);
    xml.writeEmptyElement(u"c:layout"_s);
    const auto data = resolveChartData(book, results, sheet, chart);
    const auto graph = [&](ChartKind kind, int group, int categoryId, int valueId) {
        xml.writeStartElement(u"c:"_s + tag(kind));
        const bool bars = kind == ChartKind::Column || kind == ChartKind::Bar;
        if (bars) {
            attributeElement(xml, u"barDir"_s, kind == ChartKind::Bar ? u"bar" : u"col");
            attributeElement(xml, u"grouping"_s, u"clustered");
        } else if (kind == ChartKind::Line || kind == ChartKind::Area) {
            attributeElement(xml, u"grouping"_s, u"standard");
        } else if (kind == ChartKind::Scatter) {
            attributeElement(xml, u"scatterStyle"_s, u"marker");
        } else if (kind == ChartKind::Radar) {
            attributeElement(xml, u"radarStyle"_s, u"marker");
        }
        attributeElement(xml, u"varyColors"_s, circularChart(kind) ? u"1" : u"0");
        for (int index = 0; index < data.size(); ++index) {
            const auto &series = data.at(index);
            const int role = chart.kind == ChartKind::Column && series.binding.line ? (series.binding.secondary ? 2 : 1) : 0;
            if (role == group)
                writeSeries(xml, book.sheets.at(sheet).name, kind, series, index);
        }
        auto labels = chart.labels;
        labels.percent &= circularChart(kind);
        if (labels.any())
            writeLabels(xml, labels);
        if (bars)
            attributeElement(xml, u"gapWidth"_s, u"95");
        if (circularChart(kind)) {
            attributeElement(xml, u"firstSliceAng"_s, u"270");
            if (kind == ChartKind::Doughnut)
                attributeElement(xml, u"holeSize"_s, u"52");
        } else {
            attributeElement(xml, u"axId"_s, QString::number(categoryId));
            attributeElement(xml, u"axId"_s, QString::number(valueId));
        }
        xml.writeEndElement();
    };
    const bool combo = chart.kind == ChartKind::Column;
    const bool line = combo && std::ranges::any_of(data, [](const auto &series) {
        return series.binding.line && !series.binding.secondary;
    });
    const bool secondary = combo && std::ranges::any_of(data, [](const auto &series) {
        return series.binding.line && series.binding.secondary;
    });
    graph(chart.kind, 0, 100, 200);
    if (line)
        graph(ChartKind::Line, 1, 100, 200);
    if (secondary)
        graph(ChartKind::Line, 2, 300, 400);
    if (!circularChart(chart.kind)) {
        writeAxis(xml, chart.categoryAxis, chart.kind == ChartKind::Scatter, true, chart.kind, 100, 200);
        writeAxis(xml, chart.valueAxis, true, false, chart.kind, 200, 100);
    }
    if (secondary) {
        ChartAxis hiddenCategory;
        hiddenCategory.visible = false;
        hiddenCategory.reversed = chart.categoryAxis.reversed;
        writeAxis(xml, hiddenCategory, false, true, chart.kind, 300, 400, true);
        writeAxis(xml, chart.secondaryAxis, true, false, chart.kind, 400, 300, true);
    }
    xml.writeEndElement();
    if (chart.legend) {
        xml.writeStartElement(u"c:legend"_s);
        attributeElement(xml, u"legendPos"_s, u"t");
        attributeElement(xml, u"overlay"_s, u"0");
        xml.writeEndElement();
    }
    attributeElement(xml, u"plotVisOnly"_s, u"0");
    attributeElement(xml, u"dispBlanksAs"_s, u"gap");
    xml.writeEndDocument();
    return bytes;
}

bool readChart(const QByteArray &bytes, SheetChart &chart, bool &advanced)
{
    QDomDocument xml;
    if (!xml.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing))
        return false;
    const auto root = xml.documentElement();
    const auto shape = child(root, u"chart");
    const auto plot = child(shape, u"plotArea");
    QList<QDomElement> graphs;
    QHash<QString, QDomElement> axes;
    for (auto node = plot.firstChildElement(); !node.isNull(); node = node.nextSiblingElement()) {
        if (node.localName().endsWith(u"Chart"))
            graphs.append(node);
        else if (node.localName() == u"valAx" || node.localName() == u"catAx" || node.localName() == u"dateAx")
            axes.insert(val(node, u"axId"), node);
    }
    if (graphs.isEmpty() || graphs.size() > 3)
        return false;
    if (graphs.size() > 1) {
        const auto columns = std::ranges::find_if(graphs, [](const QDomElement &graph) {
            return graph.localName() == u"barChart" && val(graph, u"barDir") == u"col";
        });
        if (columns == graphs.end())
            return false;
        std::iter_swap(graphs.begin(), columns);
    }
    const auto graph = graphs.first();
    const auto type = std::ranges::find_if(ChartKinds, [&](ChartKind candidate) { return tag(candidate) == graph.localName(); });
    if (type == ChartKinds.end())
        return false;
    chart.kind = *type == ChartKind::Column && val(graph, u"barDir") == u"bar" ? ChartKind::Bar : *type;
    chart.title = readTitle(shape);
    chart.legend = !child(shape, u"legend").isNull();
    chart.labels = readLabels(child(graph, u"dLbls"), advanced);
    advanced |= !child(shape, u"view3D").isNull();
    const auto axisIds = [](const QDomElement &element) {
        QStringList ids;
        for (auto axis = element.firstChildElement(); !axis.isNull(); axis = axis.nextSiblingElement()) {
            if (axis.localName() == u"axId")
                ids.append(axis.attribute(u"val"_s));
        }
        return ids;
    };
    const auto primary = axisIds(graph);
    if (primary.size() == 2) {
        const bool xy = chart.kind == ChartKind::Scatter;
        const auto first = axes.value(primary.at(0));
        const auto second = axes.value(primary.at(1));
        const bool swapped = xy ? val(first, u"axPos") == u"l" || val(first, u"axPos") == u"r"
                                : first.localName() == u"valAx";
        chart.categoryAxis = readAxis(swapped ? second : first, chart.kind == ChartKind::Bar, advanced);
        chart.valueAxis = readAxis(swapped ? first : second, false, advanced);
    }
    QList<std::pair<int, ChartBinding>> sorted;
    QString secondaryId;
    for (int group = 0; group < graphs.size(); ++group) {
        const auto current = graphs.at(group);
        const auto grouping = val(current, u"grouping");
        if ((group > 0 && current.localName() != u"lineChart")
            || (!grouping.isEmpty() && grouping != u"clustered" && grouping != u"standard"))
            return false;
        const auto ids = axisIds(current);
        const bool secondary = group > 0 && ids != primary;
        if (secondary) {
            if (ids.size() != 2)
                return false;
            auto second = axes.value(ids.at(1));
            if (second.localName() != u"valAx")
                second = axes.value(ids.at(0));
            const auto id = val(second, u"axId");
            if (id.isEmpty() || (!secondaryId.isEmpty() && secondaryId != id))
                return false;
            secondaryId = id;
            chart.secondaryAxis = readAxis(second, false, advanced);
        }
        const auto scatter = val(current, u"scatterStyle");
        const bool xy = chart.kind == ChartKind::Scatter;
        advanced |= xy && !scatter.isEmpty() && scatter != u"marker";
        const auto defaults = group == 0 ? chart.labels : readLabels(child(current, u"dLbls"), advanced);
        for (auto node = current.firstChildElement(); !node.isNull(); node = node.nextSiblingElement()) {
            if (node.localName() != u"ser")
                continue;
            if (sorted.size() >= MaxChartSeries)
                return false;
            ChartBinding entry;
            entry.line = group != 0;
            entry.secondary = secondary;
            QList<Value> name;
            const auto tx = child(node, u"tx");
            readSeriesSource(tx, entry.title, name, advanced);
            entry.name = name.value(0).display();
            if (entry.name.isEmpty())
                entry.name = decodeExcelText(child(tx, u"v").text());
            readSeriesSource(child(node, xy ? u"xVal" : u"cat"), entry.categories, entry.categoryCache, advanced);
            readSeriesSource(child(node, xy ? u"yVal" : u"val"), entry.values, entry.valueCache, advanced);
            const auto labels = child(node, u"dLbls");
            if (!labels.isNull() || defaults != chart.labels)
                entry.labels = readLabels(labels, advanced, defaults);
            advanced |= !child(node, u"dPt").isNull() || !child(node, u"trendline").isNull() || !child(node, u"errBars").isNull();
            bool ordered = false;
            const int order = val(node, u"order").toInt(&ordered);
            sorted.append({ordered ? order : int(sorted.size()), std::move(entry)});
        }
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (auto &series : sorted)
        chart.bindings.append(std::move(series.second));
    return true;
}

}
