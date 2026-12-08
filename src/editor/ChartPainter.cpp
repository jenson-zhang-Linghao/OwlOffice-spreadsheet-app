#include "editor/ChartPainter.h"
#include "ui/UiLanguage.h"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <numbers>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

const QColor Ink(u"#20382f"_s);
const QColor Muted(u"#596c64"_s);
const QColor Grid(u"#dce6e0"_s);

struct Scale
{
    double low;
    double high;
    double factor;

    qreal fraction(double value) const { return (value / factor - low) / (high - low); }
    QString label(qreal fraction) const { return QString::number((low + (high - low) * fraction) * factor, 'g', 4); }
};

Scale scaleFor(const ChartData &data, bool categories, bool zero)
{
    double low = 0;
    double high = 0;
    bool first = !zero;
    for (const auto &series : data) {
        for (const auto &point : categories ? series.categories : series.values) {
            if (point.type != Value::Number)
                continue;
            low = first ? point.number : qMin(low, point.number);
            high = first ? point.number : qMax(high, point.number);
            first = false;
        }
    }
    const auto factor = qMax(std::abs(low), std::abs(high));
    if (factor == 0)
        return {0, 1, 1};
    return low == high ? Scale{low / factor - 0.5, high / factor + 0.5, factor} : Scale{low / factor, high / factor, factor};
}

void label(QPainter &painter, const QRectF &area, Qt::Alignment align, const QString &text)
{
    painter.drawText(area, int(align), painter.fontMetrics().elidedText(text, Qt::ElideRight, int(area.width())));
}

int largestSeries(const ChartData &data)
{
    int count = 0;
    for (const auto &series : data)
        count = qMax(count, int(series.values.size()));
    return count;
}

const QStringList &longestLabels(const ChartData &data)
{
    return std::ranges::max_element(data, {}, [](const ChartSeriesData &series) { return series.labels.size(); })->labels;
}

void paintLegend(QPainter &painter, const QRectF &area, const QStringList &names)
{
    const int shown = qMin(int(names.size()), qMax(1, int(area.width() / 76)));
    if (!shown)
        return;
    const auto spacing = qMin(145.0, area.width() / shown);
    auto x = area.center().x() - spacing * shown / 2;
    painter.setPen(Muted);
    for (int i = 0; i < shown; ++i) {
        painter.fillRect(QRectF(x + 3, area.center().y() - 4, 8, 8), chartColor(i));
        const auto title = i + 1 == shown && names.size() > shown ? u"%1 +%2"_s.arg(names.at(i)).arg(names.size() - shown) : names.at(i);
        label(painter, QRectF(x + 16, area.top(), spacing - 20, area.height()), Qt::AlignVCenter, title);
        x += spacing;
    }
}

void paintCircular(QPainter &painter, QRectF content, const ChartSeriesData &series, bool doughnut)
{
    const auto diameter = qMin(content.width(), content.height()) * 0.94;
    const QRectF circle(content.center() - QPointF(diameter / 2, diameter / 2), QSizeF(diameter, diameter));
    double largest = 0;
    for (const auto &point : series.values)
        largest = qMax(largest, point.number);
    double total = 0;
    for (const auto &point : series.values)
        total += point.number / largest;
    int previous = 0;
    double accumulated = 0;
    for (int i = 0; i < series.values.size(); ++i) {
        const auto value = series.values.at(i).number;
        if (value <= 0)
            continue;
        accumulated += value / largest;
        const int end = qRound(accumulated / total * 5760);
        painter.setPen(QPen(Qt::white, 1));
        painter.setBrush(chartColor(i));
        painter.drawPie(circle, 1440 - previous, previous - end);
        previous = end;
    }
    if (doughnut) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawEllipse(circle.center(), diameter * .26, diameter * .26);
    }
}

void paintRadar(QPainter &painter, const QRectF &content, const ChartData &data)
{
    const int points = largestSeries(data);
    const auto values = scaleFor(data, false, true);
    const auto radius = qMax(0.0, qMin(content.width(), content.height()) / 2 - 27);
    const auto center = content.center();
    const auto locate = [&](int index, qreal extent) {
        const auto angle = (2 * index / qreal(points) - .5) * std::numbers::pi;
        return center + QPointF(std::cos(angle), std::sin(angle)) * (radius * extent);
    };
    painter.setPen(Grid);
    painter.setBrush(Qt::NoBrush);
    for (int level = 1; level <= 4; ++level) {
        QPolygonF ring;
        for (int i = 0; i < points; ++i)
            ring.append(locate(i, level / 4.0));
        painter.drawPolygon(ring);
    }
    const int step = qMax(1, (points + 7) / 8);
    for (int i = 0; i < points; i += step) {
        painter.setPen(Grid);
        painter.drawLine(center, locate(i, 1));
        painter.setPen(Muted);
        const auto at = locate(i, 1.12);
        label(painter, QRectF(at - QPointF(37, 8), QSizeF(74, 16)), Qt::AlignCenter, longestLabels(data).value(i));
    }
    for (int index = 0; index < data.size(); ++index) {
        QPainterPath path;
        bool active = false;
        int count = 0;
        for (int i = 0; i < data.at(index).values.size(); ++i) {
            const auto &point = data.at(index).values.at(i);
            if (point.type != Value::Number) {
                active = false;
                continue;
            }
            const auto at = locate(i, values.fraction(point.number));
            if (active)
                path.lineTo(at);
            else
                path.moveTo(at);
            active = true;
            ++count;
            painter.setPen(Qt::NoPen);
            painter.setBrush(chartColor(index));
            painter.drawEllipse(at, 2.4, 2.4);
        }
        if (count == points)
            path.closeSubpath();
        painter.setPen(QPen(chartColor(index), 1.7));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
}

void paintCartesian(QPainter &painter, const QRectF &content, ChartKind kind, const ChartData &data)
{
    const bool horizontal = kind == ChartKind::Bar;
    const bool scatter = kind == ChartKind::Scatter;
    const bool bars = horizontal || kind == ChartKind::Column;
    const auto plot = content.adjusted(horizontal ? 93 : 54, 6, -19, -30);
    if (plot.width() <= 0 || plot.height() <= 0)
        return;
    const auto scale = scaleFor(data, false, !scatter);
    const auto xScale = scaleFor(data, true, false);
    const int points = largestSeries(data);
    const auto slot = (horizontal ? plot.height() : plot.width()) / points;
    const auto baseline = horizontal ? plot.left() + scale.fraction(0) * plot.width() : plot.bottom() - scale.fraction(0) * plot.height();
    for (int tick = 0; tick <= 4; ++tick) {
        const auto fraction = tick / 4.0;
        const auto x = plot.left() + fraction * plot.width();
        const auto y = plot.bottom() - fraction * plot.height();
        painter.setPen(Grid);
        if (horizontal || scatter)
            painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        if (!horizontal)
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        painter.setPen(Muted);
        if (horizontal || scatter)
            label(painter, QRectF(x - 28, plot.bottom() + 3, 56, 18), Qt::AlignCenter, (horizontal ? scale : xScale).label(fraction));
        if (!horizontal)
            label(painter, QRectF(content.left() + 2, y - 9, plot.left() - content.left() - 8, 18),
                Qt::AlignVCenter | Qt::AlignRight, scale.label(fraction));
    }
    if (!scatter) {
        const auto &labels = longestLabels(data);
        const int maximum = horizontal ? qMax(1, int(plot.height() / 19)) : qMax(1, int(plot.width() / 52));
        const int step = qMax(1, (points + maximum - 1) / maximum);
        painter.setPen(Muted);
        for (int i = 0; i < points; i += step) {
            if (horizontal) {
                label(painter, QRectF(content.left() + 3, plot.top() + (i + .5) * slot - 8, plot.left() - content.left() - 10, 16),
                    Qt::AlignVCenter | Qt::AlignRight, labels.value(i));
            } else {
                const auto width = qMin(slot * step, 112.0);
                label(painter, QRectF(plot.left() + (i + .5) * slot - width / 2, plot.bottom() + 3, width, 18),
                    Qt::AlignCenter, labels.value(i));
            }
        }
    }
    painter.save();
    painter.setClipRect(plot.adjusted(-1, -1, 1, 1), Qt::IntersectClip);
    if (!scatter) {
        painter.setPen(QPen(Muted, 1));
        painter.drawLine(horizontal ? QLineF(baseline, plot.top(), baseline, plot.bottom())
                                    : QLineF(plot.left(), baseline, plot.right(), baseline));
    }
    for (int index = 0; index < data.size(); ++index) {
        const auto &series = data.at(index);
        const auto color = chartColor(index);
        painter.setPen(QPen(color, 1.7));
        painter.setBrush(color);
        QPolygonF segment;
        const auto finishSegment = [&] {
            if (segment.isEmpty())
                return;
            if (kind == ChartKind::Area && segment.size() > 1) {
                auto area = segment;
                area.append({segment.last().x(), baseline});
                area.append({segment.first().x(), baseline});
                auto translucent = color;
                translucent.setAlpha(83);
                painter.setPen(Qt::NoPen);
                painter.setBrush(translucent);
                painter.drawPolygon(area);
                painter.setPen(QPen(color, 1.7));
                painter.setBrush(color);
            }
            painter.drawPolyline(segment);
            segment.clear();
        };
        for (int point = 0; point < series.values.size(); ++point) {
            const auto &value = series.values.at(point);
            if (value.type != Value::Number) {
                finishSegment();
                continue;
            }
            const auto fraction = scale.fraction(value.number);
            if (bars) {
                const auto width = slot * .72 / data.size();
                const auto leading = (point + .14) * slot + width * index;
                const auto area = horizontal ? QRectF(QPointF(baseline, plot.top() + leading),
                    QPointF(plot.left() + fraction * plot.width(), plot.top() + leading + width))
                    : QRectF(QPointF(plot.left() + leading, baseline), QPointF(plot.left() + leading + width, plot.bottom() - fraction * plot.height()));
                painter.fillRect(area.normalized(), color);
            } else if (scatter) {
                const auto category = series.categories.value(point);
                if (category.type == Value::Number) {
                    const QPointF at(plot.left() + plot.width() * xScale.fraction(category.number), plot.bottom() - fraction * plot.height());
                    painter.drawEllipse(at, 2.8, 2.8);
                }
            } else {
                const QPointF at(plot.left() + (point + .5) * slot, plot.bottom() - fraction * plot.height());
                segment.append(at);
                if (points <= 70)
                    painter.drawEllipse(at, 1.9, 1.9);
            }
        }
        finishSegment();
    }
    painter.restore();
}

}

void paintChart(QPainter &painter, const QRectF &bounds, const SheetChart &chart, const ChartData &data, bool selected)
{
    if (bounds.isEmpty() || chart.size.isEmpty())
        return;
    painter.save();
    painter.translate(bounds.topLeft());
    painter.scale(bounds.width() / chart.size.width(), bounds.height() / chart.size.height());
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF page(QPointF(), QSizeF(chart.size));
    painter.setClipRect(page, Qt::IntersectClip);
    painter.fillRect(page, Qt::white);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(selected ? QColor(u"#147653"_s) : Grid, selected ? 2 : 1));
    painter.drawRect(page.adjusted(1, 1, -1, -1));
    const int top = chart.title.isEmpty() ? 13 : 44;
    if (!chart.title.isEmpty()) {
        auto font = painter.font();
        font.setPixelSize(17);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(Ink);
        label(painter, page.adjusted(14, 8, -14, top - page.height() - 3), Qt::AlignCenter, chart.title);
    }
    auto font = painter.font();
    font.setPixelSize(11);
    font.setBold(false);
    painter.setFont(font);
    auto content = page.adjusted(12, top, -12, -12);
    if (!plottableChartData(data, chart.kind)) {
        painter.setPen(Muted);
        label(painter, content, Qt::AlignCenter, uiText(u"暂无可绘制的数据"));
    } else {
        if (chart.legend) {
            QStringList names;
            if (circularChart(chart.kind)) {
                names = data.first().labels;
            } else {
                for (const auto &series : data)
                    names.append(series.name);
            }
            paintLegend(painter, QRectF(content.left(), content.top(), content.width(), 22), names);
            content.adjust(0, 23, 0, 0);
        }
        if (circularChart(chart.kind))
            paintCircular(painter, content, data.first(), chart.kind == ChartKind::Doughnut);
        else if (chart.kind == ChartKind::Radar)
            paintRadar(painter, content, data);
        else
            paintCartesian(painter, content, chart.kind, data);
    }
    painter.restore();
}

}
