#include "editor/SheetView.h"
#include "editor/FormulaAssist.h"
#include "editor/SheetModel.h"
#include "formula/References.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QHeaderView>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QtMath>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

Range between(Address first, Address last)
{
    return {{qMin(first.row, last.row), qMin(first.column, last.column)},
            {qMax(first.row, last.row), qMax(first.column, last.column)}};
}

QItemSelection indexes(const QAbstractItemModel *model, Range range)
{
    return {model->index(range.first.row, range.first.column),
            model->index(range.last.row, range.last.column)};
}

bool primaryModifier(Qt::KeyboardModifiers modifiers)
{
    return modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::MetaModifier);
}

QPoint containingPixel(QPointF position)
{
    // Section boundaries are exclusive at the bottom and right edges.
    return {qFloor(position.x()), qFloor(position.y())};
}

int visibleSection(const QHeaderView &header, int section, int direction)
{
    for (int i = section; i >= 0 && i < header.count(); i += direction) {
        if (!header.isSectionHidden(i))
            return i;
    }
    return -1;
}

QString referenceName(Address address, bool absoluteRow, bool absoluteColumn)
{
    auto name = columnName(address.column);
    if (absoluteColumn)
        name.prepend(u'$');
    if (absoluteRow)
        name.append(u'$');
    return name + QString::number(address.row + 1);
}

const QCursor &cellCursor()
{
    static const QCursor cursor = [] {
        QPixmap pixels(38, 38);
        pixels.setDevicePixelRatio(2);
        pixels.fill(Qt::transparent);
        QPainter painter(&pixels);
        const QPolygon cross{{7, 2}, {11, 2}, {11, 7}, {16, 7}, {16, 11}, {11, 11},
                             {11, 16}, {7, 16}, {7, 11}, {2, 11}, {2, 7}, {7, 7}};
        painter.setPen(QColor(39, 54, 47));
        painter.setBrush(Qt::white);
        painter.drawPolygon(cross);
        painter.end();
        // Qt centers the hotspot in logical pixels for a high-DPI pixmap.
        return QCursor(pixels);
    }();
    return cursor;
}

}

Range SheetView::expandedSelection(Range range) const
{
    return model() ? static_cast<const SheetModel *>(model())->sheet().expandThroughMerges(range) : range;
}

Address SheetView::selectionFocus() const
{
    const auto &owner = selectionOwner();
    return owner.m_focusActive == currentAddress() && owner.m_selectionFocus.isValid()
        ? owner.m_selectionFocus : currentAddress();
}

void SheetView::applySelection(const QItemSelection &ranges, Address active, Address focus)
{
    auto &owner = selectionOwner();
    owner.m_focusActive = active;
    owner.m_selectionFocus = focus;
    selectionModel()->setCurrentIndex(model()->index(active.row, active.column), QItemSelectionModel::NoUpdate);
    selectionModel()->select(ranges, QItemSelectionModel::ClearAndSelect);
}

void SheetView::selectRanges(const QList<Range> &ranges, Address active, Address focus)
{
    if (!model() || !selectionModel() || !active.isValid())
        return;
    selectChart();
    const auto &sheet = static_cast<const SheetModel *>(model())->sheet();
    active = sheet.anchor(active);
    QItemSelection combined;
    for (const auto &item : ranges) {
        const auto range = expandedSelection(item);
        if (range.isValid())
            combined.append(indexes(model(), range));
    }
    if (combined.isEmpty())
        combined = indexes(model(), expandedSelection({active, active}));
    const bool rows = ranges.size() == 1 && ranges.first().first.column == 0 && ranges.first().last.column == MaxColumns - 1;
    const bool columns = ranges.size() == 1 && ranges.first().first.row == 0 && ranges.first().last.row == MaxRows - 1;
    selectionOwner().m_selectionAxis = rows == columns ? SelectionAxis::Cells
        : rows ? SelectionAxis::Rows : SelectionAxis::Columns;
    applySelection(combined, active, focus.isValid() ? focus : active);
}

void SheetView::selectRange(Range range, bool scroll)
{
    if (!range.isValid())
        return;
    selectRanges({range}, range.first, range.last);
    if (scroll)
        reveal(currentAddress());
}

void SheetView::selectAll()
{
    if (!model())
        return;
    selectRanges({{{0, 0}, {MaxRows - 1, MaxColumns - 1}}},
                 currentAddress().isValid() ? currentAddress() : visibleAddress({0, 0}), selectionFocus());
}

void SheetView::startSelection(Address hit, SelectionAxis axis, Qt::KeyboardModifiers modifiers)
{
    auto &owner = selectionOwner();
    const auto &sheet = static_cast<const SheetModel *>(model())->sheet();
    auto &gesture = owner.m_gesture;
    gesture = {};
    gesture.mode = DragMode::Selection;
    gesture.axis = axis;
    const bool extend = modifiers.testFlag(Qt::ShiftModifier) && currentAddress().isValid();
    gesture.additive = primaryModifier(modifiers) && !extend;
    gesture.start = extend ? currentAddress() : hit;
    gesture.active = sheet.anchor(gesture.start);
    if (gesture.additive) {
        gesture.previous = selectionModel()->selection();
        gesture.remove = gesture.previous.contains(model()->index(hit.row, hit.column));
    }
    extendSelection(hit);
}

void SheetView::extendSelection(Address hit)
{
    auto &owner = selectionOwner();
    auto &gesture = owner.m_gesture;
    if (!hit.isValid() || gesture.last == hit)
        return;
    gesture.last = hit;
    auto range = between(gesture.start, hit);
    if (gesture.axis == SelectionAxis::Rows) {
        range.first.column = 0;
        range.last.column = MaxColumns - 1;
    } else if (gesture.axis == SelectionAxis::Columns) {
        range.first.row = 0;
        range.last.row = MaxRows - 1;
    }
    const auto change = indexes(model(), expandedSelection(range));
    auto active = gesture.active;
    auto result = change;
    if (gesture.additive) {
        result = gesture.previous;
        result.merge(change, gesture.remove ? QItemSelectionModel::Deselect : QItemSelectionModel::Select);
        if (result.isEmpty()) {
            result = indexes(model(), expandedSelection({active, active}));
        } else if (gesture.remove) {
            const auto current = currentAddress();
            if (result.contains(model()->index(current.row, current.column)))
                active = current;
            else
                active = {result.first().top(), result.first().left()};
        }
    }
    owner.m_selectionAxis = gesture.axis;
    applySelection(result, active, gesture.remove ? active : hit);
}

void SheetView::watchFormulaInput(QLineEdit *input)
{
    input->installEventFilter(this);
    const auto update = [this, input] {
        auto &owner = selectionOwner();
        if (!input->hasFocus())
            return;
        if (owner.m_gesture.mode != DragMode::Reference) {
            owner.m_pointAnchor = {};
            owner.m_pointCell = {};
        }
        refreshFormulaInput(input);
    };
    connect(input, &QLineEdit::textChanged, this, update);
    connect(input, &QLineEdit::cursorPositionChanged, this, update);
    connect(input, &QLineEdit::selectionChanged, this, update);
}

void SheetView::refreshFormulaInput(QLineEdit *input)
{
    auto &owner = selectionOwner();
    if (!input->hasFocus() || input->isReadOnly() || owner.m_formulaComposing)
        return;
    if (owner.m_formulaEditor != input) {
        owner.clearReferenceOutline();
        owner.m_formulaEditor = input;
    }
    const auto text = input->text();
    const bool formula = QStringView(text).trimmed().startsWith(u'=');
    const bool changed = std::exchange(owner.m_editingFormula, formula) != formula;
    QList<Range> outlines;
    if (formula && model()) {
        if (!owner.m_formulaAssist)
            owner.m_formulaAssist = new FormulaAssist(owner);
        owner.m_formulaAssist->refresh(input, owner.m_gesture.mode != DragMode::Reference);
        const auto &book = static_cast<const SheetModel *>(model())->workbook();
        for (const auto &reference : resolvedFormulaReferences(book, book.active, text)) {
            if (reference.sheet == book.active) {
                const auto range = expandedSelection(reference.range);
                if (!outlines.contains(range))
                    outlines.append(range);
                if (outlines.size() == 128)
                    break;
            }
        }
    } else {
        owner.m_formulaPointMode.reset();
        if (owner.m_formulaAssist)
            owner.m_formulaAssist->hide();
    }
    if (changed || outlines != owner.m_referenceOutlines) {
        owner.m_referenceOutlines = std::move(outlines);
        owner.refreshSelectionOverlays();
    }
}

void SheetView::setFormulaInput(QLineEdit *input)
{
    m_formulaInput = input;
    watchFormulaInput(input);
}

void SheetView::clearReferenceOutline()
{
    const bool repaint = !m_referenceOutlines.isEmpty() || m_editingFormula;
    m_editingFormula = false;
    m_referenceOutlines.clear();
    m_formulaEditor.clear();
    m_referenceEditor.clear();
    m_pointAnchor = {};
    m_pointCell = {};
    m_formulaPointMode.reset();
    m_formulaComposing = false;
    if (m_formulaAssist)
        m_formulaAssist->hide();
    if (m_gesture.mode == DragMode::Reference)
        endGesture();
    else if (repaint)
        refreshSelectionOverlays();
}

bool SheetView::startReference(Address hit)
{
    auto &owner = selectionOwner();
    if (owner.m_gridTool || !hit.isValid())
        return false;
    auto *line = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    if (!line || line->isReadOnly() || (line != owner.m_formulaInput
        && line != owner.m_lineEditor && std::none_of(owner.m_frozenPanes.cbegin(), owner.m_frozenPanes.cend(),
            [line](const SheetView *pane) { return pane && pane->m_lineEditor == line; })))
        return false;
    if (owner.m_formulaComposing || !beginReference(line, hit))
        return false;
    owner.m_pointAnchor = hit;
    owner.m_pointCell = hit;
    extendReference(hit);
    return true;
}

bool SheetView::beginReference(QLineEdit *line, Address anchor)
{
    auto &owner = selectionOwner();
    if (owner.m_gridTool || !anchor.isValid())
        return false;
    const auto text = line->text();
    if (!QStringView(text).trimmed().startsWith(u'='))
        return false;
    if (owner.m_formulaEditor != line)
        refreshFormulaInput(line);
    const auto cursor = line->hasSelectedText() ? line->selectionStart() : line->cursorPosition();
    const auto span = referenceAt(text, cursor);
    const bool replace = span && (!line->hasSelectedText() || line->selectionEnd() == span->end);
    if (!replace && !canPointAtFormulaOperand(text, cursor, line->hasSelectedText() ? line->selectionEnd() : cursor))
        return false;
    auto &gesture = owner.m_gesture;
    gesture = {};
    gesture.mode = DragMode::Reference;
    gesture.start = anchor;
    gesture.referenceStart = replace ? int(span->start) : cursor;
    gesture.referenceLength = replace ? int(span->end - span->start) : int(line->selectedText().size());
    if (replace) {
        gesture.absoluteFirstRow = span->first.absoluteRow;
        gesture.absoluteFirstColumn = span->first.absoluteColumn;
        const auto last = span->last.value_or(span->first);
        gesture.absoluteLastRow = last.absoluteRow;
        gesture.absoluteLastColumn = last.absoluteColumn;
    }
    owner.m_referenceEditor = line;
    return true;
}

void SheetView::extendReference(Address hit)
{
    auto &owner = selectionOwner();
    auto &gesture = owner.m_gesture;
    auto *line = owner.m_referenceEditor.data();
    if (!line || gesture.last == hit)
        return;
    gesture.last = hit;
    auto range = expandedSelection(between(gesture.start, hit));
    const auto &sheet = static_cast<const SheetModel *>(model())->sheet();
    if (const auto *merge = sheet.mergeAt(hit); merge && range == *merge)
        range = {merge->first, merge->first};
    auto reference = referenceName(range.first, gesture.absoluteFirstRow, gesture.absoluteFirstColumn);
    if (range.size() > 1)
        reference += u':' + referenceName(range.last, gesture.absoluteLastRow, gesture.absoluteLastColumn);
    if (line->text().size() - gesture.referenceLength + reference.size() > line->maxLength())
        return;
    line->setSelection(gesture.referenceStart, gesture.referenceLength);
    line->insert(reference);
    gesture.referenceLength = int(reference.size());
    owner.m_pointCell = hit;
    refreshFormulaInput(line);
}

const SheetView *SheetView::paneFor(Address address) const
{
    const auto &owner = selectionOwner();
    const bool row = address.row >= 0 && address.row < owner.m_freeze.row;
    const bool column = address.column >= 0 && address.column < owner.m_freeze.column;
    const auto *pane = row ? owner.m_frozenPanes[column ? 2 : 0] : column ? owner.m_frozenPanes[1] : &owner;
    return pane && pane->isVisible() ? pane : &owner;
}

void SheetView::focusCurrentCell()
{
    const_cast<SheetView *>(paneFor(currentAddress()))->setFocus();
}

QRect SheetView::cellRectInViewport(Address address) const
{
    const auto *pane = paneFor(address);
    const auto rect = pane->visualRect(model()->index(address.row, address.column));
    return QRect(viewport()->mapFromGlobal(pane->viewport()->mapToGlobal(rect.topLeft())), rect.size());
}

void SheetView::reveal(Address address)
{
    if (!address.isValid())
        return;
    auto &owner = selectionOwner();
    auto *horizontal = owner.horizontalScrollBar();
    auto *vertical = owner.verticalScrollBar();
    const auto saved = QPoint(horizontal->value(), vertical->value());
    owner.scrollTo(model()->index(address.row, address.column));
    if (address.column < owner.m_freeze.column)
        horizontal->setValue(saved.x());
    else if (owner.m_frozenPanes[1] && owner.m_frozenPanes[1]->isVisible()) {
        const int covered = owner.m_frozenPanes[1]->viewport()->width();
        const int hidden = covered - owner.columnViewportPosition(address.column);
        if (hidden > 0)
            horizontal->setValue(horizontal->value() - hidden);
    }
    if (address.row < owner.m_freeze.row)
        vertical->setValue(saved.y());
    else if (owner.m_frozenPanes[0] && owner.m_frozenPanes[0]->isVisible()) {
        const int covered = owner.m_frozenPanes[0]->viewport()->height();
        const int hidden = covered - owner.rowViewportPosition(address.row);
        if (hidden > 0)
            vertical->setValue(vertical->value() - hidden);
    }
}

Address SheetView::pointerAddress(QPointF global) const
{
    const auto &owner = selectionOwner();
    const auto *view = &owner;
    for (auto it = owner.m_frozenPanes.rbegin(); it != owner.m_frozenPanes.rend(); ++it) {
        if (*it && (*it)->isVisible()) {
            const auto *port = (*it)->viewport();
            if (port->rect().contains(containingPixel(port->mapFromGlobal(global)))) {
                view = *it;
                break;
            }
        }
    }
    const auto point = containingPixel(view->viewport()->mapFromGlobal(global));
    const auto bounds = view->viewport()->rect();
    if (bounds.isEmpty())
        return {};
    return {view->rowAt(qBound(0, point.y(), bounds.bottom())),
            view->columnAt(qBound(0, point.x(), bounds.right()))};
}

void SheetView::dragTo(QPointF global, bool autoscroll)
{
    auto &owner = selectionOwner();
    auto &gesture = owner.m_gesture;
    if (gesture.mode == DragMode::None)
        return;
    gesture.pointer = global;
    const auto point = containingPixel(owner.viewport()->mapFromGlobal(global));
    const auto bounds = owner.viewport()->rect();
    const auto step = [](int p, int end) {
        if (p < 0)
            return -qMin(120, 10 - p);
        return p > end ? qMin(120, 10 + p - end) : 0;
    };
    const int dx = gesture.axis == SelectionAxis::Rows ? 0 : step(point.x(), bounds.right());
    const int dy = gesture.axis == SelectionAxis::Columns ? 0 : step(point.y(), bounds.bottom());
    if (autoscroll) {
        auto *h = owner.horizontalScrollBar();
        auto *v = owner.verticalScrollBar();
        h->setValue(h->value() + dx);
        v->setValue(v->value() + dy);
    }
    if (dx || dy) {
        if (!owner.m_dragTimer.isActive())
            owner.m_dragTimer.start();
    } else {
        owner.m_dragTimer.stop();
    }
    const auto hit = pointerAddress(global);
    if (!hit.isValid())
        return;
    if (gesture.mode == DragMode::Selection) {
        extendSelection(hit);
        return;
    }
    if (gesture.mode == DragMode::Reference) {
        extendReference(hit);
        return;
    }
    auto preview = gesture.source;
    const auto &source = gesture.source;
    const int columns = hit.column < source.first.column ? source.first.column - hit.column
        : qMax(0, hit.column - source.last.column);
    const int rows = hit.row < source.first.row ? source.first.row - hit.row
        : qMax(0, hit.row - source.last.row);
    gesture.vertical = rows > 0 && (columns == 0
        || qint64(rows) * (source.last.column - source.first.column + 1)
            >= qint64(columns) * (source.last.row - source.first.row + 1));
    if (gesture.vertical) {
        preview.first.row = qMin(source.first.row, hit.row);
        preview.last.row = qMax(source.last.row, hit.row);
    } else {
        preview.first.column = qMin(source.first.column, hit.column);
        preview.last.column = qMax(source.last.column, hit.column);
    }
    if (gesture.preview != preview) {
        gesture.preview = preview;
        owner.refreshSelectionOverlays();
    }
}

void SheetView::endGesture()
{
    auto &owner = selectionOwner();
    owner.m_dragTimer.stop();
    owner.m_gesture = {};
    owner.refreshSelectionOverlays();
}

void SheetView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton || !model()) {
        QTableView::mousePressEvent(event);
        return;
    }
    auto &owner = selectionOwner();
    const auto point = containingPixel(event->position());
    if (!owner.m_editingFormula && !owner.m_gridTool) {
        const int chart = chartAt(point);
        if (chart >= 0) {
            owner.finishEditing();
            selectChart(chart);
            setFocus(Qt::MouseFocusReason);
            event->accept();
            return;
        }
    }
    selectChart();
    const Address hit{rowAt(point.y()), columnAt(point.x())};
    if (startReference(hit)) {
        event->accept();
        return;
    }
    const auto handle = fillHandleRect();
    if (handle.isValid() && handle.adjusted(-2, -2, 2, 2).contains(point)) {
        owner.m_gesture = {};
        auto &gesture = owner.m_gesture;
        gesture.mode = DragMode::Fill;
        gesture.source = selectedRange();
        gesture.preview = gesture.source;
        updateGridCursor(point);
    } else if (hit.isValid()) {
        owner.finishEditing();
        setFocus(Qt::MouseFocusReason);
        startSelection(hit, SelectionAxis::Cells, event->modifiers());
    }
    event->accept();
}

void SheetView::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons().testFlag(Qt::LeftButton) && selectionOwner().m_gesture.mode != DragMode::None)
        dragTo(event->globalPosition());
    updateGridCursor(containingPixel(event->position()));
    event->accept();
}

void SheetView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton || selectionOwner().m_gesture.mode == DragMode::None) {
        QTableView::mouseReleaseEvent(event);
        return;
    }
    dragTo(event->globalPosition());
    const auto gesture = selectionOwner().m_gesture;
    endGesture();
    const auto point = containingPixel(event->position());
    updateGridCursor(point);
    event->accept();
    if (gesture.mode == DragMode::Fill) {
        if (gesture.preview != gesture.source)
            emit selectionOwner().fillRequested(gesture.source, gesture.preview, gesture.vertical);
    } else if (gesture.mode == DragMode::Selection) {
        emit selectionGestureFinished(containingPixel(selectionOwner().viewport()->mapFromGlobal(event->globalPosition())));
    }
}

void SheetView::contextMenuEvent(QContextMenuEvent *event)
{
    if (!selectionModel()) {
        event->ignore();
        return;
    }
    if (event->reason() == QContextMenuEvent::Keyboard) {
        event->accept();
        openKeyboardContextMenu();
        return;
    }
    const int chart = chartAt(event->pos());
    selectChart(chart);
    if (chart >= 0) {
        emit selectionOwner().contextMenuPreparing();
        event->accept();
        emit gridMenuRequested(event->globalPos());
        return;
    }
    const auto index = indexAt(event->pos());
    if (!index.isValid()) {
        event->ignore();
        return;
    }
    emit selectionOwner().contextMenuPreparing();
    if (!selectionModel()->isSelected(index)) {
        const Address hit{index.row(), index.column()};
        selectRange({hit, hit}, false);
    }
    event->accept();
    emit gridMenuRequested(event->globalPos());
}

void SheetView::openKeyboardContextMenu()
{
    auto &owner = selectionOwner();
    if (const int chart = selectedChart(); chart >= 0) {
        const auto &item = static_cast<const SheetModel *>(model())->sheet().charts.at(chart);
        const auto bounds = owner.chartBounds(item).intersected(owner.viewport()->rect());
        emit owner.contextMenuPreparing();
        emit owner.gridMenuRequested(owner.viewport()->mapToGlobal(bounds.center()));
        return;
    }
    const auto address = currentAddress();
    if (!address.isValid())
        return;
    emit owner.contextMenuPreparing();
    const auto cell = owner.cellRectInViewport(address).intersected(owner.viewport()->rect());
    const auto point = cell.isValid() ? cell.bottomLeft() : owner.viewport()->rect().center();
    const auto global = owner.viewport()->mapToGlobal(point);
    const auto ranges = selectedRanges();
    const bool rows = std::all_of(ranges.cbegin(), ranges.cend(), [](Range range) {
        return range.first.column == 0 && range.last.column == MaxColumns - 1;
    });
    const bool columns = std::all_of(ranges.cbegin(), ranges.cend(), [](Range range) {
        return range.first.row == 0 && range.last.row == MaxRows - 1;
    });
    if (rows != columns)
        emit owner.headerMenuRequested(rows ? Qt::Vertical : Qt::Horizontal, global);
    else
        emit owner.gridMenuRequested(global);
}

void SheetView::editCurrentCell()
{
    if (!currentIndex().flags().testFlag(Qt::ItemIsEditable))
        return;
    auto *pane = const_cast<SheetView *>(paneFor(currentAddress()));
    pane->setFocus();
    pane->edit(currentIndex());
    if (pane->m_lineEditor)
        pane->m_lineEditor->end(false);
}

void SheetView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const auto point = containingPixel(event->position());
    if (model() && event->button() == Qt::LeftButton && !selectionOwner().m_editingFormula && !selectionOwner().m_gridTool) {
        const int chart = chartAt(point);
        if (chart >= 0) {
            selectChart(chart);
            emit selectionOwner().editChartRequested();
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::LeftButton && startReference({rowAt(point.y()), columnAt(point.x())})) {
        event->accept();
        return;
    }
    const auto handle = fillHandleRect();
    if (event->button() == Qt::LeftButton && !selectionOwner().m_gridTool
        && !(handle.isValid() && handle.adjusted(-2, -2, 2, 2).contains(point))) {
        const auto index = indexAt(point);
        if (index.isValid() && index.flags().testFlag(Qt::ItemIsEditable)) {
            endGesture();
            selectRange({{index.row(), index.column()}, {index.row(), index.column()}}, false);
            edit(currentIndex());
            if (m_lineEditor)
                m_lineEditor->end(false);
            event->accept();
            return;
        }
    }
    QTableView::mouseDoubleClickEvent(event);
}

bool SheetView::handleFormulaKey(QLineEdit *input, QKeyEvent *event)
{
    auto &owner = selectionOwner();
    if (owner.m_formulaComposing || input->isReadOnly())
        return false;
    if (owner.m_formulaAssist && owner.m_formulaAssist->handleKey(input, event))
        return true;
    const auto text = input->text();
    if (!QStringView(text).trimmed().startsWith(u'='))
        return false;
    const auto modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const auto cursor = input->hasSelectedText() ? input->selectionStart() : input->cursorPosition();
    const auto end = input->hasSelectedText() ? input->selectionEnd() : cursor;
    const auto key = event->key();
    if (key == Qt::Key_F4 && modifiers == Qt::NoModifier) {
        if (const auto span = referenceAt(text, cursor)) {
            const auto anchor = owner.m_pointAnchor;
            const auto focus = owner.m_pointCell;
            input->setSelection(int(span->start), int(span->end - span->start));
            input->insert(lockFormulaReference(text, *span));
            owner.m_pointAnchor = anchor;
            owner.m_pointCell = focus;
            return true;
        }
    }
    const bool vertical = key == Qt::Key_Up || key == Qt::Key_Down;
    const bool arrow = vertical || key == Qt::Key_Left || key == Qt::Key_Right;
    if (!(key == Qt::Key_F2 || arrow) || (modifiers & ~Qt::ShiftModifier))
        return false;
    const bool point = owner.m_formulaPointMode.value_or(owner.m_pointCell.isValid() || canPointAtFormulaOperand(text, cursor, end));
    if (key == Qt::Key_F2 && modifiers == Qt::NoModifier) {
        owner.m_formulaPointMode = !point;
        owner.m_pointAnchor = {};
        owner.m_pointCell = {};
        return true;
    }
    if (!arrow || !point || !model() || !currentAddress().isValid())
        return false;
    const auto previous = owner.m_pointCell.isValid() ? owner.m_pointCell : currentAddress();
    const auto hit = nextAddress(previous, vertical, key == Qt::Key_Up || key == Qt::Key_Left ? -1 : 1, false);
    const auto anchor = modifiers.testFlag(Qt::ShiftModifier)
        ? (owner.m_pointAnchor.isValid() ? owner.m_pointAnchor : previous) : hit;
    if (!beginReference(input, anchor))
        return false;
    owner.m_pointAnchor = anchor;
    extendReference(hit);
    endGesture();
    reveal(hit);
    return true;
}

bool SheetView::isBatchInputKey(const QKeyEvent &event)
{
    if (event.key() != Qt::Key_Return && event.key() != Qt::Key_Enter)
        return false;
    const auto modifiers = event.modifiers() & ~Qt::KeypadModifier;
#ifdef Q_OS_MACOS
    return modifiers == Qt::ControlModifier || modifiers == Qt::MetaModifier;
#else
    return modifiers == Qt::ControlModifier;
#endif
}

bool SheetView::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_lineEditor || object == m_formulaInput) {
        auto &owner = selectionOwner();
        auto *line = static_cast<QLineEdit *>(object);
        const auto type = event->type();
        if (type == QEvent::InputMethod) {
            owner.m_formulaComposing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
            if (owner.m_formulaComposing && owner.m_formulaAssist)
                owner.m_formulaAssist->suspend();
        }
        if (type == QEvent::FocusIn || type == QEvent::Resize || (type == QEvent::InputMethod && !owner.m_formulaComposing)) {
            QTimer::singleShot(0, this, [this, input = QPointer<QLineEdit>(line)] {
                if (input)
                    refreshFormulaInput(input);
            });
        } else if (type == QEvent::FocusOut && owner.m_formulaEditor == line) {
            owner.clearReferenceOutline();
        }
        if (type == QEvent::ShortcutOverride && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape
            && owner.m_formulaAssist && owner.m_formulaAssist->hasChoices(line)) {
            event->accept();
            return true;
        }
        if (object == m_formulaInput && !line->isReadOnly()
            && (type == QEvent::KeyPress || type == QEvent::ShortcutOverride)
            && isBatchInputKey(*static_cast<QKeyEvent *>(event))) {
            event->accept();
            if (type == QEvent::KeyPress && !owner.m_formulaComposing)
                emit formulaSelectionCommitRequested();
            return true;
        }
        if (type == QEvent::KeyPress && object == m_formulaInput) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (handleFormulaKey(line, key))
                return true;
            const bool traverse = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter
                || key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab;
            if (traverse && !owner.m_formulaComposing && !key->modifiers().testFlag(Qt::AltModifier)) {
                emit formulaCommitRequested();
                focusCurrentCell();
                navigate(key->key(), key->modifiers());
                return true;
            }
        }
    }
    auto *header = horizontalHeader() && object == horizontalHeader()->viewport() ? horizontalHeader()
        : verticalHeader() && object == verticalHeader()->viewport() ? verticalHeader() : nullptr;
    const bool press = event->type() == QEvent::MouseButtonPress;
    const bool move = event->type() == QEvent::MouseMove;
    const bool release = event->type() == QEvent::MouseButtonRelease;
    if (!header || !model() || !(press || move || release))
        return QTableView::eventFilter(object, event);
    auto *mouse = static_cast<QMouseEvent *>(event);
    const bool rows = header->orientation() == Qt::Vertical;
    const auto axis = rows ? SelectionAxis::Rows : SelectionAxis::Columns;
    const auto pixel = containingPixel(mouse->position());
    const int point = rows ? pixel.y() : pixel.x();
    const int section = header->logicalIndexAt(point);
    auto &owner = selectionOwner();
    if (press && mouse->button() == Qt::LeftButton && section >= 0) {
        const int offset = point - header->sectionViewportPosition(section);
        const int size = header->sectionSize(section);
        const int grip = header->style()->pixelMetric(QStyle::PM_HeaderGripMargin, nullptr, header);
        const auto &filter = static_cast<const SheetModel *>(model())->sheet().filter;
        const bool filterButton = !rows && filter.range.isValid() && size >= 20 && offset >= size - 16
            && section >= filter.range.first.column && section <= filter.range.last.column;
        if ((offset < grip && section > 0) || offset >= size - grip || filterButton)
            return QTableView::eventFilter(object, event);
        owner.finishEditing();
        setFocus(Qt::MouseFocusReason);
        auto hit = visibleAddress(rows ? Address{section, 0} : Address{0, section});
        startSelection(hit, axis, mouse->modifiers());
        return true;
    }
    if (owner.m_gesture.mode == DragMode::Selection && owner.m_gesture.axis == axis) {
        auto global = mouse->globalPosition();
        const auto edge = owner.viewport()->mapToGlobal(QPoint(0, 0));
        if (rows)
            global.setX(edge.x());
        else
            global.setY(edge.y());
        if (move && mouse->buttons().testFlag(Qt::LeftButton)) {
            dragTo(global);
            return true;
        }
        if (release && mouse->button() == Qt::LeftButton) {
            dragTo(global);
            endGesture();
            return true;
        }
    }
    return QTableView::eventFilter(object, event);
}

Address SheetView::visibleAddress(Address address) const
{
    const int row = visibleSection(*verticalHeader(), address.row, 1);
    const int column = visibleSection(*horizontalHeader(), address.column, 1);
    return {row >= 0 ? row : visibleSection(*verticalHeader(), address.row, -1),
            column >= 0 ? column : visibleSection(*horizontalHeader(), address.column, -1)};
}

Address SheetView::nextAddress(Address start, bool vertical, int direction, bool jump) const
{
    const auto &sheet = static_cast<const SheetModel *>(model())->sheet();
    const auto &header = *(vertical ? verticalHeader() : horizontalHeader());
    const auto coord = [vertical](Address cell) { return vertical ? cell.row : cell.column; };
    const auto at = [&](int section) { return vertical ? Address{section, start.column} : Address{start.row, section}; };
    const auto next = [&](Address cell) {
        const auto *span = sheet.mergeAt(cell);
        const int edge = span ? coord(direction < 0 ? span->first : span->last) : coord(cell);
        return at(visibleSection(header, edge + direction, direction));
    };
    auto candidate = next(start);
    if (!candidate.isValid())
        return start;
    const auto occupied = [&](Address cell) { return sheet.cell(sheet.anchor(cell)).hasContent(); };
    if (!jump)
        return candidate;
    if (occupied(start) && occupied(candidate)) {
        while (true) {
            const auto following = next(candidate);
            if (!following.isValid() || !occupied(following))
                break;
            candidate = following;
        }
        return candidate;
    }
    int nearest = visibleSection(header, direction > 0 ? header.count() - 1 : 0, -direction);
    const auto choose = [&](int first, int last) {
        const int edge = direction > 0 ? qMax(first, coord(candidate)) : qMin(last, coord(candidate));
        const int section = visibleSection(header, edge, direction);
        if (section >= first && section <= last && (section - nearest) * direction < 0)
            nearest = section;
    };
    const Range line{at(direction > 0 ? coord(candidate) : 0),
                     at(direction > 0 ? header.count() - 1 : coord(candidate))};
    forEachCell(sheet, line, [&](Address address, const Cell &cell) {
        if (cell.hasContent() && !header.isSectionHidden(coord(address)))
            choose(coord(address), coord(address));
    });
    for (const auto &merge : sheet.merges()) {
        if (merge.intersects(line) && sheet.cell(merge.first).hasContent())
            choose(coord(merge.first), coord(merge.last));
    }
    return at(nearest);
}

bool SheetView::navigate(int key, Qt::KeyboardModifiers modifiers)
{
    if (!model() || !currentAddress().isValid() || modifiers.testFlag(Qt::AltModifier))
        return false;
    auto &owner = selectionOwner();
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    const bool primary = primaryModifier(modifiers);
    if (key == Qt::Key_A && primary) {
        selectAll();
        return true;
    }
    if (key == Qt::Key_Space && (shift || primary)) {
        if (shift && primary) {
            selectAll();
        } else {
            const auto focus = selectionFocus();
            startSelection(currentAddress(), primary ? SelectionAxis::Columns : SelectionAxis::Rows, Qt::ShiftModifier);
            extendSelection(focus);
            endGesture();
        }
        return true;
    }
    const bool traverse = key == Qt::Key_Tab || key == Qt::Key_Backtab || key == Qt::Key_Return || key == Qt::Key_Enter;
    const bool extend = shift && !traverse;
    const auto active = currentAddress();
    const auto from = extend ? selectionFocus() : active;
    auto target = from;
    switch (key) {
    case Qt::Key_Left: target = nextAddress(from, false, -1, primary); break;
    case Qt::Key_Right: target = nextAddress(from, false, 1, primary); break;
    case Qt::Key_Up: target = nextAddress(from, true, -1, primary); break;
    case Qt::Key_Down: target = nextAddress(from, true, 1, primary); break;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: target = nextAddress(from, false, shift || key == Qt::Key_Backtab ? -1 : 1, false); break;
    case Qt::Key_Enter:
    case Qt::Key_Return: target = nextAddress(from, true, shift ? -1 : 1, false); break;
    case Qt::Key_Home: target = visibleAddress({primary ? 0 : from.row, 0}); break;
    case Qt::Key_End: {
        const auto &sheet = static_cast<const SheetModel *>(model())->sheet();
        const Range bounds{primary ? Address{0, 0} : Address{from.row, 0},
                           {primary ? MaxRows - 1 : from.row, MaxColumns - 1}};
        int last = -1;
        int row = -1;
        forEachCell(sheet, bounds, [&](Address address, const Cell &cell) {
            if (cell.hasContent() && !isRowHidden(address.row) && !isColumnHidden(address.column)) {
                last = qMax(last, address.column);
                row = qMax(row, address.row);
            }
        });
        target = visibleAddress({primary ? qMax(0, row) : from.row, qMax(0, last)});
        break;
    }
    case Qt::Key_PageUp:
    case Qt::Key_PageDown: {
        const int direction = key == Qt::Key_PageUp ? -1 : 1;
        const auto &header = *verticalHeader();
        const int pixels = header.sectionPosition(from.row) + direction * owner.viewport()->height();
        const int section = header.logicalIndexAt(pixels - header.offset());
        const int edge = direction < 0 ? 0 : header.count() - 1;
        target.row = section >= 0 ? section : visibleSection(header, edge, -direction);
        break;
    }
    default: return false;
    }
    if (!target.isValid())
        return true;
    if (extend) {
        startSelection(active, owner.m_focusActive == active ? owner.m_selectionAxis : SelectionAxis::Cells, Qt::ShiftModifier);
        extendSelection(target);
        endGesture();
    } else {
        const auto &sheet = static_cast<const SheetModel *>(model())->sheet();
        const auto anchor = sheet.anchor(target);
        selectRanges({{anchor, anchor}}, anchor, target);
    }
    reveal(target);
    if (!extend)
        focusCurrentCell();
    return true;
}

void SheetView::keyPressEvent(QKeyEvent *event)
{
    if (selectedChart() >= 0) {
        if (event->key() == Qt::Key_F2 || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            emit selectionOwner().editChartRequested();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            emit selectionOwner().deleteChartRequested();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            selectChart();
            event->accept();
            return;
        }
    }
    if (event->key() == Qt::Key_Menu || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
        event->accept();
        openKeyboardContextMenu();
    } else if (event->key() == Qt::Key_Escape) {
        endGesture();
        setClipboardOutline({});
        emit cancelToolRequested();
        event->accept();
    } else if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        emit clearRequested();
        event->accept();
    } else if (event->key() == Qt::Key_F2 && currentIndex().flags().testFlag(Qt::ItemIsEditable)) {
        editCurrentCell();
        event->accept();
    } else if (navigate(event->key(), event->modifiers())) {
        event->accept();
    } else {
        QTableView::keyPressEvent(event);
    }
}

void SheetView::updateGridCursor(QPoint point)
{
    const auto &owner = selectionOwner();
    if (!owner.m_gridTool && !owner.m_editingFormula && owner.m_gesture.mode == DragMode::None && chartAt(point) >= 0) {
        viewport()->setCursor(Qt::ArrowCursor);
        return;
    }
    const auto handle = fillHandleRect();
    if (owner.m_gridTool || owner.m_gesture.mode == DragMode::Fill
        || (handle.isValid() && handle.adjusted(-2, -2, 2, 2).contains(point)))
        viewport()->setCursor(Qt::CrossCursor);
    else
        viewport()->setCursor(cellCursor());
}

void SheetView::setGridToolActive(bool active)
{
    auto &owner = selectionOwner();
    owner.m_gridTool = active;
    owner.refreshSelectionOverlays();
}

void SheetView::setClipboardOutline(Range range)
{
    auto &owner = selectionOwner();
    if (owner.m_clipboardOutline != range) {
        owner.m_clipboardOutline = range;
        owner.refreshSelectionOverlays();
    }
}

void SheetView::refreshSelectionOverlays()
{
    const auto refresh = [](SheetView *view) {
        view->updateSelectionOutline();
        view->updateGridCursor(view->viewport()->mapFromGlobal(QCursor::pos()));
    };
    refresh(this);
    for (auto *pane : m_frozenPanes) {
        if (pane && pane->isVisible())
            refresh(pane);
    }
}

}
