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

    bool reversed;
    qreal fraction(double value) const
    {
        const auto ratio = (value / factor - low) / (high - low);
        return reversed ? 1 - ratio : ratio;
    }
    QString label(qreal fraction) const
    {
        return QString::number((low + (high - low) * (reversed ? 1 - fraction : fraction)) * factor, 'g', 5);
    }
};

Scale scaleFor(const ChartData &data, bool categories, bool zero, const ChartAxis &axis,
               std::optional<bool> secondary = {})
{
    double low = 0;
    double high = 0;
    bool first = !zero;
    for (const auto &series : data) {
        if (secondary && series.binding.secondary != *secondary)
            continue;
        for (const auto &point : categories ? series.categories : series.values) {
            if (point.type != Value::Number)
                continue;
            low = first ? point.number : qMin(low, point.number);
            high = first ? point.number : qMax(high, point.number);
            first = false;
        }
    }
    low = axis.minimum.value_or(low);
    high = axis.maximum.value_or(high);
    const auto factor = qMax(1.0, qMax(std::abs(low), std::abs(high)));
    low /= factor;
    high /= factor;
    if (high <= low) {
        if (!axis.maximum)
            high = low + .5;
        if (!axis.minimum)
            low = high - .5;
    }
    return {low, high, factor, axis.reversed};
}

void label(QPainter &painter, const QRectF &area, Qt::Alignment align, const QString &text)
{
    painter.drawText(area, int(align), painter.fontMetrics().elidedText(text, Qt::ElideRight, int(area.width())));
}

void pointLabel(QPainter &painter, QPointF at, const QString &text)
{
    if (text.isEmpty())
        return;
    painter.save();
    const int width = qMin(156, painter.fontMetrics().horizontalAdvance(text) + 6);
    const QRectF box(at.x() - width / 2.0, at.y() - 14, width, 14);
    painter.fillRect(box, QColor(255, 255, 255, 225));
    painter.setPen(Ink);
    label(painter, box.adjusted(2, 0, -2, 0), Qt::AlignCenter, text);
    painter.restore();
}

QPointF labelAnchor(QPainter &painter, QPointF point, QPointF base, ChartLabelPosition position,
                    const QString &text, bool horizontal)
{
    using Position = ChartLabelPosition;
    const qreal width = qMin(156, painter.fontMetrics().horizontalAdvance(text) + 6);
    switch (position) {
    case Position::Automatic:
    case Position::Above: return point;
    case Position::Below: return point + QPointF(0, 17);
    case Position::Left: return point + QPointF(-width / 2 - 4, 7);
    case Position::Right: return point + QPointF(width / 2 + 4, 7);
    case Position::BestFit:
    case Position::Center: return (point + base) / 2 + QPointF(0, 7);
    case Position::InsideBase:
    case Position::InsideEnd:
    case Position::OutsideEnd: {
        const auto direction = horizontal ? QPointF(point.x() < base.x() ? -width / 2 - 3 : width / 2 + 3, 0)
                                          : QPointF(0, point.y() < base.y() ? -9 : 9);
        const auto center = position == Position::InsideBase ? base + direction
            : position == Position::InsideEnd ? point - direction : point + direction;
        return center + QPointF(0, 7);
    }
    }
    return point;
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

void paintCircular(QPainter &painter, QRectF content, const ChartSeriesData &series, const SheetChart &chart)
{
    const auto diameter = qMin(content.width(), content.height()) * 0.94;
    const QRectF circle(content.center() - QPointF(diameter / 2, diameter / 2), QSizeF(diameter, diameter));
    double largest = 0;
    for (const auto &point : series.values)
        largest = qMax(largest, point.number);
    double total = 0;
    for (const auto &point : series.values)
        total += point.number / largest;
    QList<std::pair<QPointF, QString>> labels;
    const auto settings = chartLabels(chart, series.binding);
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
        if (settings.any() && (end - previous >= 70 || series.values.size() < 10)) {
            const auto angle = (previous + end) / 11520.0 * 2 * std::numbers::pi - std::numbers::pi / 2;
            const auto point = QPointF(std::cos(angle), std::sin(angle));
            const auto at = circle.center() + point * (diameter * .34);
            const auto text = chartPointLabel(series, i, settings, value / largest / total);
            using Position = ChartLabelPosition;
            const auto placed = settings.position == Position::OutsideEnd ? circle.center() + point * (diameter * .48)
                : labelAnchor(painter, at, at, settings.position, text, false);
            labels.append({placed, text});
        }
        previous = end;
    }
    if (chart.kind == ChartKind::Doughnut) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawEllipse(circle.center(), diameter * .26, diameter * .26);
    }
    for (const auto &[at, text] : labels)
        pointLabel(painter, at, text);
}

void paintRadar(QPainter &painter, const QRectF &content, const ChartData &data, const SheetChart &chart)
{
    const int points = largestSeries(data);
    const auto values = scaleFor(data, false, true, {});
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
    QList<std::pair<QPointF, QString>> labels;
    for (int index = 0; index < data.size(); ++index) {
        const auto settings = chartLabels(chart, data.at(index).binding);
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
            if (settings.any() && i % qMax(1, points / 24) == 0) {
                const auto text = chartPointLabel(data.at(index), i, settings);
                labels.append({labelAnchor(painter, at, at, settings.position, text, false), text});
            }
        }
        if (count == points)
            path.closeSubpath();
        painter.setPen(QPen(chartColor(index), 1.7));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
    for (const auto &[at, text] : labels)
        pointLabel(painter, at, text);
}

void paintCartesian(QPainter &painter, const QRectF &content, const SheetChart &chart, const ChartData &data)
{
    const auto kind = chart.kind;
    const bool horizontal = kind == ChartKind::Bar;
    const bool scatter = kind == ChartKind::Scatter;
    const bool bars = horizontal || kind == ChartKind::Column;
    const auto &category = chart.categoryAxis;
    const auto &value = chart.valueAxis;
    const auto &secondary = chart.secondaryAxis;
    const bool hasSecondary = kind == ChartKind::Column && std::ranges::any_of(data, [](const auto &series) {
        return series.binding.line && series.binding.secondary;
    });
    const auto &bottomAxis = horizontal ? value : category;
    const auto &leftAxis = horizontal ? category : value;
    const bool bottomTitle = bottomAxis.visible && !bottomAxis.title.isEmpty();
    const bool leftTitle = leftAxis.visible && !leftAxis.title.isEmpty();
    const bool rightTitle = hasSecondary && secondary.visible && !secondary.title.isEmpty();
    const auto plot = content.adjusted((leftAxis.visible ? (horizontal ? 93 : 54) : 12) + (leftTitle ? 17 : 0),
                                      6, -(hasSecondary && secondary.visible ? 56 : 19) - (rightTitle ? 17 : 0),
                                      -(bottomAxis.visible ? 25 : 8) - (bottomTitle ? 18 : 0));
    if (plot.width() <= 0 || plot.height() <= 0)
        return;
    const auto scale = scaleFor(data, false, !scatter && bars, value, false);
    const auto xScale = scaleFor(data, true, false, category);
    const auto otherScale = scaleFor(data, false, false, secondary, true);
    const int points = largestSeries(data);
    const auto slot = (horizontal ? plot.height() : plot.width()) / points;
    const auto baselineFraction = qBound(0.0, scale.fraction(0), 1.0);
    const auto baseline = horizontal ? plot.left() + baselineFraction * plot.width() : plot.bottom() - baselineFraction * plot.height();
    const auto categoryAt = [&](int index) {
        return (category.reversed ? (points - index - .5) : (index + .5)) * slot;
    };
    for (int tick = 0; tick <= 4; ++tick) {
        const auto fraction = tick / 4.0;
        const auto x = plot.left() + fraction * plot.width();
        const auto y = plot.bottom() - fraction * plot.height();
        painter.setPen(Grid);
        if ((horizontal && value.gridLines) || (scatter && category.gridLines))
            painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        if (!horizontal && value.gridLines)
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        if (hasSecondary && secondary.gridLines) {
            painter.setPen(QPen(Grid.darker(110), 1, Qt::DashLine));
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        }
        painter.setPen(Muted);
        if (bottomAxis.visible && (horizontal || scatter))
            label(painter, QRectF(x - 28, plot.bottom() + 3, 56, 18), Qt::AlignCenter, (horizontal ? scale : xScale).label(fraction));
        if (leftAxis.visible && !horizontal)
            label(painter, QRectF(content.left() + (leftTitle ? 18 : 2), y - 9, leftTitle ? 30 : 46, 18),
                  Qt::AlignVCenter | Qt::AlignRight, scale.label(fraction));
        if (hasSecondary && secondary.visible)
            label(painter, QRectF(plot.right() + 5, y - 9, 49, 18), Qt::AlignVCenter, otherScale.label(fraction));
    }
    if (!scatter) {
        const auto &labels = longestLabels(data);
        const int maximum = horizontal ? qMax(1, int(plot.height() / 19)) : qMax(1, int(plot.width() / 52));
        const int step = qMax(1, (points + maximum - 1) / maximum);
        for (int i = 0; i < points; i += step) {
            const auto at = categoryAt(i);
            painter.setPen(Grid);
            if (horizontal && category.gridLines)
                painter.drawLine(QPointF(plot.left(), plot.top() + at), QPointF(plot.right(), plot.top() + at));
            else if (!horizontal && category.gridLines)
                painter.drawLine(QPointF(plot.left() + at, plot.top()), QPointF(plot.left() + at, plot.bottom()));
            if (!category.visible)
                continue;
            painter.setPen(Muted);
            if (horizontal) {
                label(painter, QRectF(content.left() + (leftTitle ? 20 : 3), plot.top() + at - 8, 81, 16),
                      Qt::AlignVCenter | Qt::AlignRight, labels.value(i));
            } else {
                const auto width = qMin(slot * step, 112.0);
                label(painter, QRectF(plot.left() + at - width / 2, plot.bottom() + 3, width, 18), Qt::AlignCenter, labels.value(i));
            }
        }
    }
    painter.setPen(Ink);
    if (bottomTitle)
        label(painter, QRectF(plot.left(), content.bottom() - 16, plot.width(), 16), Qt::AlignCenter, bottomAxis.title);
    const auto verticalTitle = [&](qreal x, const QString &title, int rotation) {
        painter.save();
        painter.translate(x, plot.center().y());
        painter.rotate(rotation);
        label(painter, QRectF(-plot.height() / 2, -8, plot.height(), 16), Qt::AlignCenter, title);
        painter.restore();
    };
    if (leftTitle)
        verticalTitle(content.left() + 7, leftAxis.title, -90);
    if (rightTitle)
        verticalTitle(content.right() - 7, secondary.title, 90);
    QList<std::pair<QPointF, QString>> pointLabels;
    const auto barCount = std::ranges::count_if(data, [kind](const auto &series) {
        return kind != ChartKind::Column || !series.binding.line;
    });
    int barIndex = 0;
    painter.save();
    painter.setClipRect(plot.adjusted(-1, -1, 1, 1), Qt::IntersectClip);
    if (!scatter && category.visible) {
        painter.setPen(QPen(Muted, 1));
        painter.drawLine(horizontal ? QLineF(baseline, plot.top(), baseline, plot.bottom())
                                    : QLineF(plot.left(), baseline, plot.right(), baseline));
    }
    for (int index = 0; index < data.size(); ++index) {
        const auto &series = data.at(index);
        const auto color = chartColor(index);
        const auto settings = chartLabels(chart, series.binding);
        const bool alternate = kind == ChartKind::Column && series.binding.line;
        const bool isBar = bars && !alternate;
        const auto &seriesScale = alternate && series.binding.secondary ? otherScale : scale;
        const int offset = isBar ? barIndex++ : 0;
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
            const auto fraction = seriesScale.fraction(value.number);
            const auto lateral = categoryAt(point);
            QPointF at;
            if (isBar) {
                const auto width = slot * .72 / barCount;
                const auto leading = lateral - slot * .36 + width * offset;
                at = horizontal ? QPointF(plot.left() + fraction * plot.width(), plot.top() + leading + width / 2)
                                : QPointF(plot.left() + leading + width / 2, plot.bottom() - fraction * plot.height());
                const auto area = horizontal ? QRectF(QPointF(baseline, at.y() - width / 2), QPointF(at.x(), at.y() + width / 2))
                                            : QRectF(QPointF(at.x() - width / 2, baseline), QPointF(at.x() + width / 2, at.y()));
                painter.fillRect(area.normalized(), color);
            } else if (scatter) {
                const auto x = series.categories.value(point);
                if (x.type != Value::Number)
                    continue;
                at = QPointF(plot.left() + plot.width() * xScale.fraction(x.number), plot.bottom() - fraction * plot.height());
                painter.drawEllipse(at, 2.8, 2.8);
            } else {
                at = QPointF(plot.left() + lateral, plot.bottom() - fraction * plot.height());
                segment.append(at);
                if (points <= 70)
                    painter.drawEllipse(at, 1.9, 1.9);
            }
            if (settings.any() && plot.adjusted(-1, -1, 1, 1).contains(at) && point % qMax(1, points / 40) == 0) {
                const auto text = chartPointLabel(series, point, settings);
                const auto base = !isBar ? at : horizontal ? QPointF(baseline, at.y()) : QPointF(at.x(), baseline);
                pointLabels.append({labelAnchor(painter, at, base, settings.position, text, horizontal), text});
            }
        }
        finishSegment();
    }
    painter.restore();
    for (const auto &[at, text] : pointLabels)
        pointLabel(painter, at, text);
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
            paintCircular(painter, content, data.first(), chart);
        else if (chart.kind == ChartKind::Radar)
            paintRadar(painter, content, data, chart);
        else
            paintCartesian(painter, content, chart, data);
    }
    painter.restore();
}

}
