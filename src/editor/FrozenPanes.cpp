#include "editor/SheetView.h"
#include "ui/UiLanguage.h"

#include <QHeaderView>
#include <QResizeEvent>
#include <QScrollBar>
#include <QWheelEvent>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

int frozenExtent(const QHeaderView &header, int count, int viewport)
{
    int pixels = 0;
    for (int index = 0; index < count && pixels < viewport; ++index)
        pixels += header.sectionSize(index);
    return qBound(0, pixels, qMax(0, viewport - 12));
}

struct ScrollAnchor
{
    int section;
    qreal fraction;
};

ScrollAnchor anchorAt(const QHeaderView &header, int pixel)
{
    const int section = header.logicalIndexAt(pixel);
    return {section, section < 0 ? 0.0
        : (pixel - header.sectionViewportPosition(section)) / qreal(header.sectionSize(section))};
}

void alignAnchor(QScrollBar &scroll, const QHeaderView &header, ScrollAnchor anchor, int inset)
{
    if (anchor.section >= 0 && anchor.section < header.count()) {
        const int offset = qRound(header.sectionSize(anchor.section) * anchor.fraction);
        scroll.setValue(header.sectionPosition(anchor.section) + offset - inset);
    }
}

}

void SheetView::applyZoom(const Sheet &sheet, const QSet<int> &filteredRows)
{
    const auto insetX = [&] { return frozenExtent(*horizontalHeader(), m_freeze.column, viewport()->width()); };
    const auto insetY = [&] { return frozenExtent(*verticalHeader(), m_freeze.row, viewport()->height()); };
    const auto left = anchorAt(*horizontalHeader(), insetX());
    const auto top = anchorAt(*verticalHeader(), insetY());
    applyGeometry(sheet, filteredRows);
    alignAnchor(*horizontalScrollBar(), *horizontalHeader(), left, insetX());
    alignAnchor(*verticalScrollBar(), *verticalHeader(), top, insetY());
}

void SheetView::scrollToRangeStart(Range range)
{
    const auto alignRange = [](QScrollBar &scroll, const QHeaderView &header, int first, int last, int frozen, int viewport) {
        first = qMax(first, frozen);
        while (first <= last && header.isSectionHidden(first))
            ++first;
        if (first <= last)
            alignAnchor(scroll, header, {first, 0}, frozenExtent(header, frozen, viewport));
    };
    alignRange(*horizontalScrollBar(), *horizontalHeader(), range.first.column, range.last.column,
        m_freeze.column, viewport()->width());
    alignRange(*verticalScrollBar(), *verticalHeader(), range.first.row, range.last.row,
        m_freeze.row, viewport()->height());
}

void SheetView::applyFrozenPanes(const Sheet &sheet, const QSet<int> &filteredRows)
{
    m_freeze = sheet.freeze;
    const bool rows = m_freeze.row > 0;
    const bool columns = m_freeze.column > 0;
    if (rows || columns) {
        const std::array needed{rows, columns, rows && columns};
        for (size_t index = 0; index < needed.size(); ++index) {
            if (!needed[index])
                continue;
            auto *&pane = m_frozenPanes[index];
            if (!pane) {
                pane = new SheetView(this);
                pane->m_frozenOwner = this;
                pane->setAccessibleName(uiText(u"冻结的单元格"));
                pane->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                pane->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                pane->setAutoScroll(false);
                pane->setModel(model());
                pane->setSelectionModel(selectionModel());
                connect(pane, &SheetView::gridMenuRequested, this, &SheetView::gridMenuRequested);
                connect(pane, &SheetView::headerMenuRequested, this, &SheetView::headerMenuRequested);
                connect(pane, &SheetView::filterColumnRequested, this, &SheetView::filterColumnRequested);
                connect(pane, &SheetView::clearRequested, this, &SheetView::clearRequested);
                connect(pane, &SheetView::cancelToolRequested, this, &SheetView::cancelToolRequested);
                connect(pane, &SheetView::selectionGestureFinished, this, &SheetView::selectionGestureFinished);
                connect(pane->horizontalHeader(), &QHeaderView::sectionResized, horizontalHeader(),
                    [this](int index, int, int newSize) { horizontalHeader()->resizeSection(index, newSize); });
                connect(pane->verticalHeader(), &QHeaderView::sectionResized, verticalHeader(),
                    [this](int index, int, int newSize) { verticalHeader()->resizeSection(index, newSize); });
            }
            pane->applyGeometry(sheet, filteredRows);
        }
        for (auto &line : m_frozenLines) {
            if (!line) {
                line = new QFrame(this);
                line->setStyleSheet(u"background: #83a598;"_s);
                line->setAttribute(Qt::WA_TransparentForMouseEvents);
            }
        }
    }
    updateFrozenGeometry();
}

void SheetView::updateFrozenGeometry()
{
    if (!m_frozenLines.front())
        return;
    const auto viewportRect = viewport()->geometry();
    const int frozenWidth = frozenExtent(*horizontalHeader(), m_freeze.column, viewportRect.width());
    const int frozenHeight = frozenExtent(*verticalHeader(), m_freeze.row, viewportRect.height());
    const int left = viewportRect.left();
    const int top = viewportRect.top();
    const auto show = [&](int index, QSize size, int h, int v, bool visible) {
        auto *pane = m_frozenPanes.at(index);
        if (!pane)
            return;
        pane->setVisible(visible);
        if (!visible)
            return;
        pane->setGeometry(QRect(QPoint(0, 0), size));
        pane->horizontalScrollBar()->setValue(h);
        pane->verticalScrollBar()->setValue(v);
        pane->raise();
    };
    show(0, {left + viewportRect.width(), top + frozenHeight}, horizontalScrollBar()->value(), 0, frozenHeight > 0);
    show(1, {left + frozenWidth, top + viewportRect.height()}, 0, verticalScrollBar()->value(), frozenWidth > 0);
    show(2, {left + frozenWidth, top + frozenHeight}, 0, 0, frozenHeight > 0 && frozenWidth > 0);
    m_frozenLines[0]->setGeometry(0, top + frozenHeight - 1, left + viewportRect.width(), 1);
    m_frozenLines[1]->setGeometry(left + frozenWidth - 1, 0, 1, top + viewportRect.height());
    m_frozenLines[0]->setVisible(frozenHeight > 0);
    m_frozenLines[1]->setVisible(frozenWidth > 0);
    m_frozenLines[0]->raise();
    m_frozenLines[1]->raise();
}

void SheetView::resizeEvent(QResizeEvent *event)
{
    QTableView::resizeEvent(event);
    updateFrozenGeometry();
}

void SheetView::wheelEvent(QWheelEvent *event)
{
    if (m_frozenOwner)
        m_frozenOwner->QTableView::wheelEvent(event);
    else
        QTableView::wheelEvent(event);
}

}
