#include "editor/SheetView.h"
#include "editor/BorderPen.h"
#include "editor/SheetModel.h"

#include <QHeaderView>
#include <QPainter>
#include <cmath>
#include <numeric>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

struct Section
{
    int index;
    int start;
    int end;
};

struct Axis
{
    QList<Section> sections;
    int before = -1;
    int after = -1;

    QList<int> indices() const
    {
        QList<int> result;
        if (before >= 0)
            result.append(before);
        for (const auto &section : sections)
            result.append(section.index);
        if (after >= 0)
            result.append(after);
        return result;
    }
};

int adjacentVisible(const QHeaderView &header, int section, int direction)
{
    for (int index = section + direction; index >= 0 && index < header.count(); index += direction) {
        if (!header.isSectionHidden(index))
            return index;
    }
    return -1;
}

Axis visibleAxis(const QHeaderView &header, int start, int end)
{
    Axis axis;
    for (int pixel = start; pixel <= end;) {
        const int index = header.logicalIndexAt(pixel);
        if (index < 0)
            break;
        const int position = header.sectionViewportPosition(index);
        const int next = position + header.sectionSize(index);
        if (next <= pixel)
            break;
        axis.sections.append(Section{index, position, next});
        pixel = next;
    }
    if (!axis.sections.isEmpty()) {
        axis.before = adjacentVisible(header, axis.sections.first().index, -1);
        axis.after = adjacentVisible(header, axis.sections.last().index, 1);
    }
    return axis;
}

using MergeLookup = QHash<CellKey, const Range *>;

struct BorderStroke
{
    QLineF line;
    const Border *border;
    bool horizontal;
};

MergeLookup visibleMerges(const QList<Range> &merges, const Axis &rows, const Axis &columns)
{
    if (merges.isEmpty())
        return {};
    const auto rowIndices = rows.indices();
    const auto columnIndices = columns.indices();
    const Range bounds{{rowIndices.first(), columnIndices.first()},
                       {rowIndices.last(), columnIndices.last()}};
    MergeLookup result;
    for (const auto &merge : merges) {
        if (!merge.intersects(bounds))
            continue;
        for (const int row : rowIndices) {
            if (row < merge.first.row || row > merge.last.row)
                continue;
            for (const int column : columnIndices) {
                if (column >= merge.first.column && column <= merge.last.column)
                    result.insert(Address{row, column}.key(), &merge);
            }
        }
    }
    return result;
}

const Border &cellEdge(const SheetModel &model, Address address, const Range *merge,
                       const Border CellStyle::*side)
{
    static const Border empty;
    if (!address.isValid())
        return empty;
    if (merge) {
        // XLSX can store perimeter formatting in the covered cells of a merge.
        if (side == &CellStyle::left) address.column = merge->first.column;
        if (side == &CellStyle::right) address.column = merge->last.column;
        if (side == &CellStyle::top) address.row = merge->first.row;
        if (side == &CellStyle::bottom) address.row = merge->last.row;
    }
    const auto &border = model.cellStyle(address).*side;
    return merge && border.line.isEmpty() ? model.cellStyle(merge->first).*side : border;
}

void strokeBorder(QPainter &painter, const BorderStroke &stroke, const QPoint &offset)
{
    const auto &[line, border, horizontal] = stroke;
    auto pen = borderPen(*border);
    const qreal scale = painter.device()->devicePixelRatioF();
    const int pixels = qMax(1, qRound(pen.widthF() * scale));
    const qreal width = pixels / scale;
    pen.setWidthF(width);
    if (pen.style() != Qt::SolidLine) {
        // Anchor dash phase to the sheet so clipping and scrolling cannot shift the pattern.
        const auto dashes = pen.dashPattern();
        const qreal period = std::accumulate(dashes.cbegin(), dashes.cend(), 0.0);
        const qreal beginning = horizontal ? line.x1() + offset.x() : line.y1() + offset.y();
        pen.setDashOffset(std::fmod(beginning / width, period));
    }
    painter.setPen(pen);
    const auto draw = [&](qreal gap) {
        const qreal coordinate = horizontal ? line.y1() : line.x1();
        const qreal edge = std::round((coordinate + gap) * scale - pixels / 2.0);
        const qreal shift = (edge + pixels / 2.0) / scale - coordinate;
        painter.drawLine(horizontal ? line.translated(0, shift) : line.translated(shift, 0));
    };
    if (border->line == u"double") {
        draw(-1);
        draw(1);
    } else {
        draw(0);
    }
}

void paintBoundaries(QPainter &painter, const SheetModel &model, const Axis &across, const Axis &along,
                     const MergeLookup &merges, bool horizontal, bool showGrid, QList<BorderStroke> &borders)
{
    static const QPen gridPen(QColor(u"#dce6e1"_s), 1, Qt::SolidLine, Qt::FlatCap);
    const auto precedingSide = horizontal ? &CellStyle::bottom : &CellStyle::right;
    const auto followingSide = horizontal ? &CellStyle::top : &CellStyle::left;
    for (qsizetype i = 0; i <= across.sections.size(); ++i) {
        const int previous = i == 0 ? across.before : across.sections.at(i - 1).index;
        const bool trailing = i == across.sections.size();
        const int next = trailing ? across.after : across.sections.at(i).index;
        const int edge = trailing ? across.sections.last().end : across.sections.at(i).start;
        const qreal coordinate = edge + (previous < 0 ? 0.5 : -0.5);
        for (const auto &[parallel, start, end] : along.sections) {
            const Address a = horizontal ? Address{previous, parallel} : Address{parallel, previous};
            const Address b = horizontal ? Address{next, parallel} : Address{parallel, next};
            const auto *first = a.isValid() ? merges.value(a.key()) : nullptr;
            const auto *second = b.isValid() ? merges.value(b.key()) : nullptr;
            if (first && first == second)
                continue;

            const QLineF line = horizontal ? QLineF(start, coordinate, end, coordinate)
                                           : QLineF(coordinate, start, coordinate, end);
            const auto &preceding = cellEdge(model, a, first, precedingSide);
            // At shared edges, use the upper cell's bottom or the left cell's right side first.
            const auto &border = preceding.line.isEmpty() ? cellEdge(model, b, second, followingSide) : preceding;
            if (!border.line.isEmpty()) {
                if (!borders.isEmpty() && borders.last().horizontal == horizontal
                    && borders.last().line.p2() == line.p1() && *borders.last().border == border)
                    borders.last().line.setP2(line.p2());
                else
                    borders.append(BorderStroke{line, &border, horizontal});
            } else if (showGrid && previous >= 0) {
                painter.setPen(gridPen);
                painter.drawLine(line);
            }
        }
    }
}

}

void SheetView::paintCellEdges(QPainter &painter, const QRect &bounds) const
{
    if (!model())
        return;
    // A stroke can extend into a neighboring cell outside the dirty rectangle.
    const auto dirty = bounds.adjusted(-3, -3, 3, 3).intersected(viewport()->rect());
    const auto rows = visibleAxis(*verticalHeader(), dirty.top(), dirty.bottom());
    const auto columns = visibleAxis(*horizontalHeader(), dirty.left(), dirty.right());
    if (rows.sections.isEmpty() || columns.sections.isEmpty())
        return;
    const auto merges = visibleMerges(m_merges, rows, columns);
    const auto &sheet = *static_cast<const SheetModel *>(model());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QList<BorderStroke> borders;
    paintBoundaries(painter, sheet, rows, columns, merges, true, m_gridLines, borders);
    paintBoundaries(painter, sheet, columns, rows, merges, false, m_gridLines, borders);
    const QPoint offset(horizontalHeader()->offset(), verticalHeader()->offset());
    for (const auto &stroke : borders)
        strokeBorder(painter, stroke, offset);
    painter.restore();
}

}
