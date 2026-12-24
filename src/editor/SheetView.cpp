#include "editor/SheetView.h"
#include "ui/UiLanguage.h"
#include "editor/ChartPainter.h"
#include "editor/SheetModel.h"

#include <QApplication>
#include <QHeaderView>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QTextBoundaryFinder>
#include <QTextLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

const QColor SelectionTint(u"#d9eee5"_s);
const QColor SelectionOutline(u"#147653"_s);
const QColor ReferenceColors[]{QColor(u"#2864b3"_s), QColor(u"#ad3456"_s), QColor(u"#644caf"_s),
                               QColor(u"#218171"_s), QColor(u"#a35819"_s), QColor(u"#08768a"_s)};
const QColor CellForeground(u"#1b3028"_s);
constexpr int SelectionOutlineWidth = 2;
constexpr int CellTextPadding = 6;

class FilterHeader final : public QHeaderView
{
public:
    explicit FilterHeader(SheetView *view) : QHeaderView(Qt::Horizontal, view), m_view(view) {}

    void setFilter(const AutoFilter &filter)
    {
        m_filter = filter;
        viewport()->update();
    }

protected:
    void paintSection(QPainter *painter, const QRect &rect, int index) const override
    {
        QHeaderView::paintSection(painter, rect, index);
        if (!contains(index) || rect.width() < 20)
            return;
        const auto x = rect.right() - 9;
        const auto y = rect.center().y();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(m_filter.hasColumn(index) ? u"#167757"_s : u"#68857a"_s));
        painter->drawPolygon(QPolygon{{x - 3, y - 1}, {x + 3, y - 1}, {x, y + 3}});
        painter->restore();
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        const int point = qRound(event->position().x());
        const int section = logicalIndexAt(point);
        if (event->button() == Qt::LeftButton && overFilter(point, section)) {
            emit m_view->filterColumnRequested(section);
            event->accept();
            return;
        }
        QHeaderView::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        QHeaderView::mouseMoveEvent(event);
        const int point = int(event->position().x());
        if (event->buttons() == Qt::NoButton) {
            if (overFilter(point, logicalIndexAt(point)))
                viewport()->setCursor(Qt::PointingHandCursor);
            else if (viewport()->cursor().shape() == Qt::PointingHandCursor)
                viewport()->unsetCursor();
        }
    }

private:
    bool overFilter(int point, int section) const
    {
        if (!contains(section) || sectionSize(section) < 20)
            return false;
        const int edge = sectionViewportPosition(section) + sectionSize(section);
        const int grip = style()->pixelMetric(QStyle::PM_HeaderGripMargin, nullptr, this);
        return point >= edge - 16 && point < edge - grip;
    }

    bool contains(int column) const
    {
        return m_filter.range.isValid() && column >= m_filter.range.first.column && column <= m_filter.range.last.column;
    }

    SheetView *m_view;
    AutoFilter m_filter;
};

QRegion frameRegion(const QRect &bounds, int width)
{
    return QRegion(bounds) - QRegion(bounds.adjusted(width, width, -width, -width));
}

void paintFrame(QPainter &painter, const QRect &bounds, int width, const QColor &color)
{
    for (const auto &strip : frameRegion(bounds, width))
        painter.fillRect(strip, color);
}

QRect sharedEdgeBounds(const SheetView &view, QRect cell)
{
    if (!cell.isValid())
        return {};
    // Shared grid strokes occupy the last pixel of the preceding section.
    if (cell.left() + view.horizontalHeader()->offset() > 0)
        cell.setLeft(cell.left() - 1);
    if (cell.top() + view.verticalHeader()->offset() > 0)
        cell.setTop(cell.top() - 1);
    return cell;
}

int cellIndent(const QFont &font, const CellStyle &style)
{
    return style.indent == 0 ? 0 : qRound(style.indent * QFontMetricsF(font).horizontalAdvance(u"   "_s));
}

void drawCellText(QPainter &painter, QRectF area, QString text, const CellStyle &style, int align)
{
    if (style.rotation == 255) {
        QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, text);
        QString stacked;
        qsizetype from = 0;
        for (auto to = boundary.toNextBoundary(); to >= 0; to = boundary.toNextBoundary()) {
            if (!stacked.isEmpty() && !stacked.endsWith(QChar::LineSeparator))
                stacked += QChar::LineSeparator;
            const auto item = QStringView(text).sliced(from, to - from);
            stacked += item == u"\n" ? QString(QChar::LineSeparator) : item.toString();
            from = to;
        }
        text = std::move(stacked);
    } else if (style.rotation) {
        const qreal width = qAbs(style.rotation) == 90 ? area.height() : area.width();
        const qreal height = qAbs(style.rotation) == 90 ? area.width() : area.height();
        painter.translate(area.center());
        painter.rotate(-style.rotation);
        area = QRectF(-width / 2, -height / 2, width, height);
    }
    const auto indent = cellIndent(painter.font(), style);
    if (align & Qt::AlignRight)
        area.adjust(0, 0, -indent, 0);
    else if (align & Qt::AlignLeft)
        area.adjust(indent, 0, 0, 0);
    if (area.width() <= 0 || area.height() <= 0)
        return;

    const bool wrap = style.wrap || style.rotation == 255 || text.contains(u'\n');
    if (!wrap) {
        text = painter.fontMetrics().elidedText(text, Qt::ElideRight, qFloor(area.width()));
        if (!style.doubleUnderline) {
            painter.drawText(area, align | Qt::TextSingleLine, text);
            return;
        }
    }
    text.replace(u'\n', QChar::LineSeparator);
    QTextLayout layout(text, painter.font());
    QTextOption option;
    option.setWrapMode(wrap ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
    option.setAlignment(Qt::Alignment(align) & Qt::AlignHorizontal_Mask);
    layout.setTextOption(option);
    layout.beginLayout();
    qreal height = 0;
    while (height < area.height()) {
        auto line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(area.width());
        line.setPosition({0, height});
        height += line.height() + (style.doubleUnderline ? 2 : 0);
    }
    layout.endLayout();
    if (height <= 0)
        return;
    const auto extra = qMax(0.0, area.height() - height);
    const QPointF origin(area.left(), area.top() + (align & Qt::AlignBottom ? extra : align & Qt::AlignVCenter ? extra / 2 : 0));
    layout.draw(&painter, origin);
    if (!style.doubleUnderline)
        return;
    for (int i = 0; i < layout.lineCount(); ++i) {
        const auto line = layout.lineAt(i);
        const auto width = line.naturalTextWidth();
        const auto gap = qMax(0.0, area.width() - width);
        const auto x = origin.x() + (align & Qt::AlignRight ? gap : align & Qt::AlignHCenter ? gap / 2 : 0);
        const auto y = origin.y() + line.y() + line.ascent() + 1;
        painter.drawLine(QLineF(x, y, x + width, y));
        painter.drawLine(QLineF(x, y + 2, x + width, y + 2));
    }
}

class CellInput final : public QLineEdit
{
public:
    explicit CellInput(QWidget *parent) : QLineEdit(parent)
    {
        setObjectName(u"cellEdit"_s);
        setFrame(false);
        setMaxLength(MaxCellText);
        setAttribute(Qt::WA_InputMethodEnabled);
    }

    bool composing() const { return m_composing; }
    Address address;
    bool accepted = true;
    bool toSelection = false;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QLineEdit::paintEvent(event);
        QPainter painter(this);
        paintFrame(painter, rect(), SelectionOutlineWidth, SelectionOutline);
    }

    void inputMethodEvent(QInputMethodEvent *event) override
    {
        m_composing = !event->preeditString().isEmpty();
        QLineEdit::inputMethodEvent(event);
    }

private:
    bool m_composing = false;
};

class CellDelegate final : public QStyledItemDelegate
{
public:
    explicit CellDelegate(SheetView *view) : QStyledItemDelegate(view), m_view(view) {}

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &index) const override
    {
        auto *line = new CellInput(parent);
        line->address = {index.row(), index.column()};
        const auto *model = static_cast<const SheetModel *>(index.model());
        const auto style = model->displayStyle({index.row(), index.column()});
        auto font = index.data(Qt::FontRole).value<QFont>();
        font.setBold(style.bold);
        line->setFont(font);
        line->setAlignment(Qt::Alignment(index.data(Qt::TextAlignmentRole).toInt()));
        const auto background = style.background.isValid() ? style.background : QColor(Qt::white);
        auto palette = line->palette();
        palette.setColor(QPalette::Text, style.foreground.isValid() ? style.foreground : CellForeground);
        palette.setColor(QPalette::Highlight, SelectionTint);
        palette.setColor(QPalette::HighlightedText, CellForeground);
        line->setPalette(palette);
        line->setStyleSheet(u"border: none; padding: 0; background-color: rgba(%1, %2, %3, %4);"_s
            .arg(background.red()).arg(background.green()).arg(background.blue()).arg(background.alpha()));
        connect(line, &QLineEdit::textChanged, line, [this, line, cell = QPersistentModelIndex(index)] {
            if (cell.isValid()) {
                QStyleOptionViewItem option;
                option.rect = m_view->visualRect(cell);
                updateEditorGeometry(line, option, cell);
            }
        });
        emit m_view->editorOpened(line);
        return line;
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        auto *line = static_cast<CellInput *>(object);
        const auto type = event->type();
        if ((type == QEvent::KeyPress || type == QEvent::ShortcutOverride)
            && SheetView::isBatchInputKey(*static_cast<QKeyEvent *>(event))) {
            event->accept();
            if (type == QEvent::KeyPress && !line->composing()) {
                const QPointer guard(line);
                line->toSelection = true;
                emit commitData(line);
                if (guard) {
                    line->toSelection = false;
                    if (line->accepted)
                        emit closeEditor(line, QAbstractItemDelegate::NoHint);
                }
            }
            return true;
        }
        if (type == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            const auto code = key->key();
            if (line->composing())
                return false;
            if (m_view->handleFormulaKey(line, key))
                return true;
            if ((code == Qt::Key_Return || code == Qt::Key_Enter || code == Qt::Key_Tab || code == Qt::Key_Backtab)
                && !key->modifiers().testFlag(Qt::AltModifier)) {
                emit commitData(line);
                emit closeEditor(line, QAbstractItemDelegate::NoHint);
                QKeyEvent navigation(QEvent::KeyPress, code, key->modifiers());
                QApplication::sendEvent(m_view, &navigation);
                return true;
            }
        }
        return QStyledItemDelegate::eventFilter(object, event);
    }

    void setEditorData(QWidget *editor, const QModelIndex &index) const override
    {
        auto *line = static_cast<QLineEdit *>(editor);
        line->setText(index.data(Qt::EditRole).toString());
        line->selectAll();
    }

    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override
    {
        auto *line = static_cast<CellInput *>(editor);
        line->accepted = model->setData(index, line->text(), line->toSelection ? int(SheetModel::SelectionInputRole) : int(Qt::EditRole));
    }

    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override
    {
        const auto cell = option.rect;
        auto bounds = sharedEdgeBounds(*m_view, cell);
        if (!bounds.isValid())
            return;
        auto *line = static_cast<QLineEdit *>(editor);
        const auto *model = static_cast<const SheetModel *>(index.model());
        const auto style = model->cellStyle({index.row(), index.column()});
        const auto alignment = line->alignment();
        const int indent = alignment.testFlag(Qt::AlignHCenter) ? 0 : cellIndent(line->font(), style);
        const int leftPadding = cell.left() - bounds.left() + CellTextPadding;
        const int padding = leftPadding + CellTextPadding;
        const int available = qMax(bounds.width(), m_view->viewport()->width() - bounds.left());
        const int textWidth = line->fontMetrics().horizontalAdvance(line->text());
        bounds.setWidth(qBound(bounds.width(), textWidth + padding + indent + 2, available));
        const int fittingIndent = qBound(0, indent, qMax(0, bounds.width() - padding - 2));
        const bool alignRight = alignment.testFlag(Qt::AlignRight);
        // QLineEdit adds a two-pixel horizontal inset to the configured margins.
        constexpr int lineEditInset = 2;
        line->setTextMargins(leftPadding - lineEditInset + (alignRight ? 0 : fittingIndent),
                             cell.top() - bounds.top() + 1,
                             CellTextPadding - lineEditInset + (alignRight ? fittingIndent : 0), 1);
        line->setGeometry(bounds);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto *model = static_cast<const SheetModel *>(index.model());
        const Address address{index.row(), index.column()};
        const auto style = model->displayStyle(address);
        painter->save();
        painter->setClipRect(option.rect);
        painter->fillRect(option.rect, style.background.isValid() ? style.background : QColor(Qt::white));
        if (option.state & QStyle::State_Selected && m_view->currentIndex() != index) {
            if (style.background.isValid()) {
                auto tint = SelectionTint;
                tint.setAlpha(120);
                painter->fillRect(option.rect, tint);
            } else {
                painter->fillRect(option.rect, SelectionTint);
            }
        }
        const auto &rect = option.rect;
        if (!style.diagonal.line.isEmpty()) {
            const auto &line = style.diagonal.line;
            const auto width = line == u"thick" ? 3 : line.startsWith(u"medium") ? 2 : 1;
            const auto pattern = line == u"dotted" ? Qt::DotLine : line.contains(u"dash", Qt::CaseInsensitive) ? Qt::DashLine : Qt::SolidLine;
            painter->setPen(QPen(style.diagonal.color.isValid() ? style.diagonal.color : QColor(u"#344c43"_s), width, pattern));
            if (style.diagonalDown) painter->drawLine(rect.topLeft(), rect.bottomRight());
            if (style.diagonalUp) painter->drawLine(rect.bottomLeft(), rect.topRight());
        }
        if (model->hasNote(address)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(u"#c34445"_s));
            painter->drawPolygon(QPolygon{rect.topRight(), rect.topRight() + QPoint(-6, 0), rect.topRight() + QPoint(0, 6)});
        }
        const auto text = index.data().toString();
        if (!text.isEmpty()) {
            painter->setPen(style.foreground.isValid() ? style.foreground : CellForeground);
            auto font = index.data(Qt::FontRole).value<QFont>();
            if (style.doubleUnderline)
                font.setUnderline(false);
            font.setBold(style.bold);
            painter->setFont(font);
            const int align = index.data(Qt::TextAlignmentRole).toInt();
            const auto textRect = rect.adjusted(CellTextPadding, 1, -CellTextPadding, -1);
            drawCellText(*painter, textRect, text, style, align);
        }
        painter->restore();
    }

private:
    SheetView *m_view;
};

void applySections(QHeaderView *header, int defaultSize, const QMap<int, int> &sizes,
                   const QSet<int> &hidden, QSet<int> &appliedSizes, QSet<int> &appliedHidden, int zoom)
{
    const QSignalBlocker blocker(header);
    const bool updates = header->updatesEnabled();
    header->setUpdatesEnabled(false);
    const auto scaled = [zoom, minimum = header->minimumSectionSize()](int size) {
        return qMax(minimum, qRound(size * zoom / 100.0));
    };
    const int defaultPixels = scaled(defaultSize);
    if (header->defaultSectionSize() != defaultPixels)
        header->setDefaultSectionSize(defaultPixels);

    // Resize only visible sections with an explicit size, or one that is being removed.
    // QHeaderView keeps the size of a section while it is hidden.
    auto resize = std::move(appliedSizes);
    appliedSizes.clear();
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it)
        appliedSizes.insert(it.key());
    resize.unite(appliedSizes);
    const auto shown = appliedHidden - hidden;
    const auto concealed = hidden - appliedHidden;
    for (const int index : shown)
        header->setSectionHidden(index, false);
    for (const int index : concealed)
        header->setSectionHidden(index, true);
    resize.unite(shown);
    for (const int index : resize) {
        if (hidden.contains(index))
            continue;
        const int size = scaled(sizes.value(index, defaultSize));
        if (header->sectionSize(index) != size)
            header->resizeSection(index, size);
    }
    appliedHidden = hidden;
    header->setUpdatesEnabled(updates);
}

}

SheetView::SheetView(QWidget *parent) : QTableView(parent)
{
    setHorizontalHeader(new FilterHeader(this));
    setObjectName(u"sheetGrid"_s);
    setAccessibleName(uiText(u"工作表网格"));
    setAttribute(Qt::WA_InputMethodEnabled);
    setItemDelegate(new CellDelegate(this));
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setFocusPolicy(Qt::TabFocus);
    setMouseTracking(true);
    setAutoScroll(false);
    m_dragTimer.setInterval(45);
    connect(&m_dragTimer, &QTimer::timeout, this, [this] { dragTo(m_gesture.pointer, true); });
    setWordWrap(false);
    setShowGrid(false);
    setCornerButtonEnabled(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setEditTriggers(DoubleClicked | EditKeyPressed | AnyKeyPressed);
    horizontalHeader()->setHighlightSections(true);
    verticalHeader()->setHighlightSections(true);
    horizontalHeader()->setFixedHeight(26);
    verticalHeader()->setFixedWidth(62);
    horizontalHeader()->setMinimumSectionSize(5);
    verticalHeader()->setMinimumSectionSize(5);
    horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    verticalHeader()->setDefaultAlignment(Qt::AlignRight | Qt::AlignVCenter);
    horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    verticalHeader()->setSectionResizeMode(QHeaderView::Interactive);

    connect(this, &SheetView::editorOpened, this, [this](QLineEdit *line) {
        m_lineEditor = line;
        watchFormulaInput(line);
        connect(line, &QLineEdit::textChanged, line, [this] { emit selectionOwner().cellDraftChanged(); });
        selectionOwner().refreshSelectionOverlays();
    });
    for (auto *header : {horizontalHeader(), verticalHeader()}) {
        header->setMouseTracking(true);
        header->viewport()->installEventFilter(this);
        connect(header, &QHeaderView::sectionResized, this, &SheetView::updateSelectionOutline);
        header->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(header, &QWidget::customContextMenuRequested, this, [this, header](const QPoint &point) {
            const int section = header->logicalIndexAt(point);
            if (section < 0)
                return;
            const bool rows = header->orientation() == Qt::Vertical;
            emit selectionOwner().contextMenuPreparing();
            const auto index = rows ? Address{section, 0} : Address{0, section};
            const auto selection = selectedRanges();
            const bool alreadySelected = std::any_of(selection.cbegin(), selection.cend(), [&](Range range) {
                return range.contains(index)
                    && (rows ? range.last.column == MaxColumns - 1 : range.last.row == MaxRows - 1);
            });
            if (!alreadySelected) {
                startSelection(visibleAddress(index), rows ? SelectionAxis::Rows : SelectionAxis::Columns, Qt::NoModifier);
                endGesture();
            }
            emit headerMenuRequested(header->orientation(), header->viewport()->mapToGlobal(point));
        });
    }
}

void SheetView::applyGeometry(const Sheet &sheet, const QSet<int> &filteredRows)
{
    applySections(horizontalHeader(), sheet.defaultColumnWidth, sheet.columnWidths,
                  sheet.hiddenColumns, m_sizedColumns, m_hiddenColumns, sheet.zoom);
    applySections(verticalHeader(), sheet.defaultRowHeight, sheet.rowHeights,
                  sheet.hiddenRows | filteredRows, m_sizedRows, m_hiddenRows, sheet.zoom);
    if (m_merges != sheet.merges()) {
        clearSpans();
        m_merges = sheet.merges();
        for (const auto &range : m_merges)
            setSpan(range.first.row, range.first.column,
                    range.last.row - range.first.row + 1, range.last.column - range.first.column + 1);
    }
    m_gridLines = sheet.gridLines;
    horizontalHeader()->setVisible(sheet.headings);
    verticalHeader()->setVisible(sheet.headings);
    setCornerButtonEnabled(sheet.headings);
    static_cast<FilterHeader *>(horizontalHeader())->setFilter(sheet.filter);
    updateGeometries();
    viewport()->update();
    if (!m_frozenOwner)
        applyFrozenPanes(sheet, filteredRows);
    updateGridCursor(viewport()->mapFromGlobal(QCursor::pos()));
}

bool SheetView::finishEditing(bool keepRejected)
{
    for (auto *pane : m_frozenPanes) {
        if (pane && !pane->finishEditing(keepRejected) && keepRejected)
            return false;
    }
    if (!m_lineEditor)
        return true;
    const QPointer line(static_cast<CellInput *>(m_lineEditor.data()));
    commitData(line);
    if (keepRejected && line && !line->accepted) {
        line->setFocus();
        return false;
    }
    if (line)
        closeEditor(line, QAbstractItemDelegate::NoHint);
    return true;
}

bool SheetView::hasCellDraft() const
{
    return (m_lineEditor && m_lineEditor->isModified()) ||
        std::ranges::any_of(m_frozenPanes, [](const auto *pane) { return pane && pane->hasCellDraft(); });
}

std::optional<PendingCellInput> SheetView::pendingCellInput() const
{
    if (m_lineEditor && m_lineEditor->isModified()) {
        const auto *line = static_cast<const CellInput *>(m_lineEditor.data());
        return PendingCellInput{line->address, line->text(), line->cursorPosition(), true};
    }
    for (const auto *pane : m_frozenPanes) {
        if (pane) {
            if (auto input = pane->pendingCellInput())
                return input;
        }
    }
    return std::nullopt;
}

bool SheetView::restoreCellInput(const PendingCellInput &input)
{
    editCurrentCell();
    auto *pane = paneFor(currentAddress());
    if (!pane->m_lineEditor)
        return false;
    auto *line = pane->m_lineEditor.data();
    line->setText(input.text);
    line->setModified(true);
    line->setCursorPosition(input.cursor);
    emit selectionOwner().cellDraftChanged();
    return true;
}

Address SheetView::currentAddress() const
{
    return {currentIndex().row(), currentIndex().column()};
}

QList<Range> SheetView::selectedRanges() const
{
    QList<Range> ranges;
    for (const auto &range : selectionModel()->selection())
        ranges.append(Range{{range.top(), range.left()}, {range.bottom(), range.right()}});
    if (ranges.isEmpty() && currentAddress().isValid())
        ranges.append({currentAddress(), currentAddress()});
    return ranges;
}

Range SheetView::selectedRange() const
{
    const auto ranges = selectedRanges();
    return ranges.size() == 1 ? ranges.first() : Range{};
}

void SheetView::inputMethodEvent(QInputMethodEvent *event)
{
    if (!m_lineEditor && currentIndex().flags().testFlag(Qt::ItemIsEditable))
        edit(currentIndex());
    if (m_lineEditor) {
        QCoreApplication::sendEvent(m_lineEditor, event);
        return;
    }
    QTableView::inputMethodEvent(event);
}

QRect SheetView::outlineBounds(Range range) const
{
    if (!range.isValid())
        return {};
    const int left = columnViewportPosition(range.first.column);
    const int top = rowViewportPosition(range.first.row);
    const int right = columnViewportPosition(range.last.column) + columnWidth(range.last.column);
    const int bottom = rowViewportPosition(range.last.row) + rowHeight(range.last.row);
    if (left >= right || top >= bottom)
        return {};
    return sharedEdgeBounds(*this, QRect(left, top, right - left, bottom - top));
}

QList<QRect> SheetView::selectionOutlineRects() const
{
    QList<QRect> rects;
    if (!selectionModel())
        return rects;
    for (const auto &range : selectedRanges()) {
        if (range == selectionOwner().m_clipboardOutline)
            continue;
        const auto rect = outlineBounds(range.first == range.last ? expandedSelection(range) : range);
        if (rect.intersects(viewport()->rect()))
            rects.append(rect);
    }
    return rects;
}

QRect SheetView::fillHandleRect() const
{
    const auto &owner = selectionOwner();
    if (!selectionModel() || owner.m_gridTool || owner.m_lineEditor || owner.m_editingFormula || owner.m_selectedChart >= 0
        || !currentIndex().flags().testFlag(Qt::ItemIsEditable))
        return {};
    for (auto *pane : owner.m_frozenPanes) {
        if (pane && pane->m_lineEditor)
            return {};
    }
    const auto range = selectedRange();
    if (!range.isValid() || range.last.row - range.first.row + 1 == MaxRows
        || range.last.column - range.first.column + 1 == MaxColumns
        || static_cast<const SheetModel *>(model())->sheet().intersectsMerge(range))
        return {};
    if (paneFor(range.last) != this)
        return {};
    const auto rect = outlineBounds(range);
    const auto corner = rect.bottomRight();
    const QRect handle(corner - QPoint(3, 3), QSize(7, 7));
    return rect.isValid() && viewport()->rect().contains(corner) ? handle : QRect{};
}

QRegion SheetView::overlayRegion() const
{
    const auto &owner = selectionOwner();
    QRegion region(fillHandleRect());
    for (const auto &bounds : selectionOutlineRects())
        region |= frameRegion(bounds, SelectionOutlineWidth);
    region |= frameRegion(outlineBounds(owner.m_clipboardOutline), 1);
    if (owner.m_gesture.preview != owner.m_gesture.source)
        region |= frameRegion(outlineBounds(owner.m_gesture.preview), 1);
    for (const auto &range : owner.m_referenceOutlines)
        region |= frameRegion(outlineBounds(range), SelectionOutlineWidth);
    return region;
}

void SheetView::updateSelectionOutline()
{
    // Qt invalidates changed cells. The outlines and handle also move inside cells that stay selected.
    const auto dirty = m_paintedSelectionOutline | overlayRegion();
    viewport()->update(dirty.intersected(viewport()->rect()));
}

void SheetView::selectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
    QTableView::selectionChanged(selected, deselected);
    updateSelectionOutline();
}

void SheetView::currentChanged(const QModelIndex &current, const QModelIndex &previous)
{
    QTableView::currentChanged(current, previous);
    updateSelectionOutline();
}

void SheetView::scrollContentsBy(int dx, int dy)
{
    QTableView::scrollContentsBy(dx, dy);
    // Scrolling can copy the outline together with the cells in the backing store.
    m_paintedSelectionOutline |= m_paintedSelectionOutline.translated(dx, dy);
    m_paintedSelectionOutline &= viewport()->rect();
    updateSelectionOutline();
    if (!selectionOwner().m_traceRanges.isEmpty())
        viewport()->update();
    updateFrozenGeometry();
    if (!m_frozenOwner && m_formulaEditor && m_editingFormula)
        refreshFormulaInput(m_formulaEditor);
}

void SheetView::setFormulaTrace(Address origin, QList<Range> ranges, bool dependents)
{
    auto &owner = selectionOwner();
    if (owner.m_traceRanges.isEmpty() && ranges.isEmpty())
        return;
    owner.m_traceOrigin = origin;
    owner.m_traceRanges = std::move(ranges);
    owner.m_traceDependents = dependents;
    owner.viewport()->update();
    for (auto *pane : owner.m_frozenPanes) {
        if (pane && pane->isVisible())
            pane->viewport()->update();
    }
}

void SheetView::paintFormulaTrace(QPainter &painter) const
{
    const auto &owner = selectionOwner();
    if (owner.m_traceRanges.isEmpty())
        return;
    const auto origin = outlineBounds({owner.m_traceOrigin, owner.m_traceOrigin});
    if (!origin.isValid())
        return;
    const QColor blue(u"#2367aa"_s);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(blue, 1.5));
    painter.setBrush(blue);
    for (const auto &range : owner.m_traceRanges) {
        const auto bounds = outlineBounds(range);
        if (!bounds.isValid())
            continue;
        paintFrame(painter, bounds, 1, blue);
        const QPointF related(qBound(bounds.left(), origin.center().x(), bounds.right()),
                              qBound(bounds.top(), origin.center().y(), bounds.bottom()));
        const QPointF center = origin.center();
        const QPointF from = owner.m_traceDependents ? center : related;
        const QPointF to = owner.m_traceDependents ? related : center;
        const auto delta = to - from;
        const auto length = std::hypot(delta.x(), delta.y());
        if (length < 8)
            continue;
        const auto direction = delta / length;
        const QPointF side(-direction.y() * 3, direction.x() * 3);
        const auto base = to - direction * 7;
        painter.drawLine(from, base);
        painter.drawEllipse(from, 2.5, 2.5);
        painter.drawPolygon(QPolygonF{to, base + side, base - side});
    }
    painter.restore();
}

QRect SheetView::chartBounds(const SheetChart &chart) const
{
    if (!chart.anchor.isValid())
        return {};
    const auto *pane = paneFor(chart.anchor);
    const QPoint cell(pane->columnViewportPosition(chart.anchor.column), pane->rowViewportPosition(chart.anchor.row));
    const auto scale = static_cast<const SheetModel *>(model())->sheet().zoom / 100.0;
    const auto origin = pane == this ? cell : viewport()->mapFromGlobal(pane->viewport()->mapToGlobal(cell));
    return {origin + chart.offset * scale, chart.size * scale};
}

int SheetView::chartAt(QPoint point) const
{
    if (!model())
        return -1;
    const auto &charts = static_cast<const SheetModel *>(model())->sheet().charts;
    for (int i = int(charts.size()) - 1; i >= 0; --i) {
        if (chartBounds(charts.at(i)).contains(point))
            return i;
    }
    return -1;
}

int SheetView::selectedChart() const
{
    return selectionOwner().m_selectedChart;
}

void SheetView::selectChart(int index)
{
    auto &owner = selectionOwner();
    if (owner.m_selectedChart == index)
        return;
    owner.m_selectedChart = index;
    owner.viewport()->update();
    for (auto *pane : owner.m_frozenPanes) {
        if (pane && pane->isVisible())
            pane->viewport()->update();
    }
    emit owner.chartSelectionChanged();
}

void SheetView::paintEvent(QPaintEvent *event)
{
    QTableView::paintEvent(event);
    if (!model())
        return;
    QPainter painter(viewport());
    paintCellEdges(painter, event->rect());
    const auto *sheetModel = static_cast<const SheetModel *>(model());
    const auto &sheet = sheetModel->sheet();
    if (!sheet.pictures.isEmpty()) {
        const qreal scale = sheet.zoom / 100.0;
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        for (const auto &picture : sheet.pictures) {
            const QPoint cell(columnViewportPosition(picture.anchor.column), rowViewportPosition(picture.anchor.row));
            const QRect bounds(cell + picture.offset * scale, picture.size * scale);
            if (bounds.intersects(event->rect()))
                painter.drawImage(bounds, picture.image);
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    }
    paintFormulaTrace(painter);
    for (const auto &bounds : selectionOutlineRects())
        paintFrame(painter, bounds, SelectionOutlineWidth, SelectionOutline);

    const auto &owner = selectionOwner();
    painter.setPen(QPen(SelectionOutline, 1, Qt::DashLine, Qt::FlatCap));
    const auto paintDashed = [&](Range range) {
        const auto bounds = outlineBounds(range);
        if (!bounds.isValid())
            return;
        painter.save();
        painter.setClipRegion(frameRegion(bounds, 1), Qt::IntersectClip);
        painter.drawRect(QRectF(bounds).adjusted(0.5, 0.5, -0.5, -0.5));
        painter.restore();
    };
    paintDashed(owner.m_clipboardOutline);
    if (owner.m_gesture.preview != owner.m_gesture.source)
        paintDashed(owner.m_gesture.preview);
    for (qsizetype index = 0; index < owner.m_referenceOutlines.size(); ++index)
        paintFrame(painter, outlineBounds(owner.m_referenceOutlines.at(index)),
            SelectionOutlineWidth, ReferenceColors[index % std::size(ReferenceColors)]);
    const auto handle = fillHandleRect();
    if (handle.isValid()) {
        // Both fills stay inside the rectangle invalidated when the handle moves.
        painter.fillRect(handle, SelectionOutline);
        painter.fillRect(handle.adjusted(1, 1, -1, -1), Qt::white);
    }
    for (int i = 0; i < sheet.charts.size(); ++i) {
        const auto &chart = sheet.charts.at(i);
        const auto bounds = chartBounds(chart);
        if (bounds.intersects(event->rect()))
            paintChart(painter, bounds, chart, sheetModel->chartData(i), i == owner.m_selectedChart);
    }

    m_paintedSelectionOutline -= event->region();
    m_paintedSelectionOutline |= overlayRegion() & event->region();
}

void SheetView::commitData(QWidget *editor)
{
    if (m_lineEditor != editor || m_committingCell)
        return;
    const QScopedValueRollback committing(m_committingCell, true);
    QTableView::commitData(editor);
}

void SheetView::closeEditor(QWidget *editor, QAbstractItemDelegate::EndEditHint hint)
{
    if (m_lineEditor != editor || m_committingCell)
        return;
    if (selectionOwner().m_formulaEditor == editor || selectionOwner().m_referenceEditor == editor)
        selectionOwner().clearReferenceOutline();
    m_lineEditor.clear();
    QTableView::closeEditor(editor, hint);
    emit selectionOwner().cellDraftChanged();
    selectionOwner().refreshSelectionOverlays();
}

}
