#pragma once

#include "model/CellInput.h"

#include <QPointer>
#include <QRegion>
#include <QTableView>
#include <QTimer>
#include <array>

class QLineEdit;
class QKeyEvent;
class QPainter;

namespace hump {

class FormulaAssist;

class SheetView final : public QTableView
{
    Q_OBJECT

public:
    explicit SheetView(QWidget *parent);
    void applyGeometry(const Sheet &sheet, const QSet<int> &filteredRows = {});
    void applyZoom(const Sheet &sheet, const QSet<int> &filteredRows);
    void scrollToRangeStart(Range range);
    bool finishEditing(bool keepRejected = false);
    bool hasCellDraft() const;
    std::optional<PendingCellInput> pendingCellInput() const;
    bool restoreCellInput(const PendingCellInput &input);
    bool isComposing() const { return selectionOwner().m_formulaComposing; }
    void editCurrentCell();
    void focusCurrentCell();
    Address currentAddress() const;
    QRect cellRectInViewport(Address address) const;
    Range selectedRange() const;
    QList<Range> selectedRanges() const;
    void selectRange(Range range, bool scroll = true);
    void selectRanges(const QList<Range> &ranges, Address active, Address focus);
    Address selectionFocus() const;
    void setGridToolActive(bool active);
    void setClipboardOutline(Range range);
    void setFormulaTrace(Address origin = {}, QList<Range> ranges = {}, bool dependents = false);
    void setFormulaInput(QLineEdit *input);
    int selectedChart() const;
    void selectChart(int index = -1);
    bool handleFormulaKey(QLineEdit *input, QKeyEvent *event);
    static bool isBatchInputKey(const QKeyEvent &event);
    void selectAll() override;

signals:
    void editorOpened(QLineEdit *editor);
    void cellDraftChanged();
    void clearRequested();
    void contextMenuPreparing();
    void gridMenuRequested(const QPoint &globalPosition);
    void headerMenuRequested(Qt::Orientation orientation, const QPoint &globalPosition);
    void selectionGestureFinished(const QPoint &position);
    void cancelToolRequested();
    void filterColumnRequested(int column);
    void fillRequested(hump::Range source, hump::Range destination, bool vertical);
    void formulaCommitRequested();
    void formulaSelectionCommitRequested();
    void chartSelectionChanged();
    void editChartRequested();
    void deleteChartRequested();

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void selectionChanged(const QItemSelection &selected, const QItemSelection &deselected) override;
    void currentChanged(const QModelIndex &current, const QModelIndex &previous) override;
    void scrollContentsBy(int dx, int dy) override;
    void commitData(QWidget *editor) override;
    void closeEditor(QWidget *editor, QAbstractItemDelegate::EndEditHint hint) override;

private:
    void paintCellEdges(QPainter &painter, const QRect &bounds) const;
    void paintFormulaTrace(QPainter &painter) const;
    QRect chartBounds(const SheetChart &chart) const;
    int chartAt(QPoint point) const;
    QRect outlineBounds(Range range) const;
    QList<QRect> selectionOutlineRects() const;
    QRect fillHandleRect() const;
    QRegion overlayRegion() const;
    void updateSelectionOutline();
    void refreshSelectionOverlays();
    void updateGridCursor(QPoint point);
    SheetView &selectionOwner() { return m_frozenOwner ? *m_frozenOwner : *this; }
    const SheetView &selectionOwner() const { return m_frozenOwner ? *m_frozenOwner : *this; }
    enum class SelectionAxis { Cells, Rows, Columns };
    enum class DragMode { None, Selection, Fill, Reference };
    struct Gesture {
        DragMode mode = DragMode::None;
        SelectionAxis axis = SelectionAxis::Cells;
        Address start;
        Address last;
        Address active;
        QItemSelection previous;
        bool additive = false;
        bool remove = false;
        bool vertical = false;
        QPointF pointer;
        Range source;
        Range preview;
        int referenceStart = 0;
        int referenceLength = 0;
        bool absoluteFirstRow = false;
        bool absoluteFirstColumn = false;
        bool absoluteLastRow = false;
        bool absoluteLastColumn = false;
    };
    Range expandedSelection(Range range) const;
    void applySelection(const QItemSelection &ranges, Address active, Address focus);
    void startSelection(Address hit, SelectionAxis axis, Qt::KeyboardModifiers modifiers);
    void extendSelection(Address hit);
    bool startReference(Address hit);
    bool beginReference(QLineEdit *input, Address anchor);
    void extendReference(Address hit);
    void watchFormulaInput(QLineEdit *input);
    void refreshFormulaInput(QLineEdit *input);
    void clearReferenceOutline();
    void dragTo(QPointF global, bool autoscroll = false);
    void endGesture();
    Address pointerAddress(QPointF global) const;
    Address visibleAddress(Address address) const;
    Address nextAddress(Address start, bool vertical, int direction, bool jump) const;
    bool navigate(int key, Qt::KeyboardModifiers modifiers);
    void reveal(Address address);
    void openKeyboardContextMenu();
    const SheetView *paneFor(Address address) const;
    void applyFrozenPanes(const Sheet &sheet, const QSet<int> &filteredRows);
    void updateFrozenGeometry();

    QPointer<QLineEdit> m_lineEditor;
    bool m_committingCell = false;
    QPointer<QLineEdit> m_formulaInput;
    QPointer<QLineEdit> m_referenceEditor;
    QPointer<QLineEdit> m_formulaEditor;
    FormulaAssist *m_formulaAssist = nullptr;
    QSet<int> m_sizedRows;
    QSet<int> m_sizedColumns;
    QSet<int> m_hiddenRows;
    QSet<int> m_hiddenColumns;
    QList<Range> m_merges;
    bool m_gridLines = true;
    QRegion m_paintedSelectionOutline;
    Address m_selectionFocus;
    Address m_focusActive;
    SelectionAxis m_selectionAxis = SelectionAxis::Cells;
    Gesture m_gesture;
    QTimer m_dragTimer;
    Range m_clipboardOutline;
    QList<Range> m_referenceOutlines;
    Address m_pointAnchor;
    Address m_pointCell;
    std::optional<bool> m_formulaPointMode;
    Address m_traceOrigin;
    QList<Range> m_traceRanges;
    bool m_traceDependents = false;
    bool m_gridTool = false;
    bool m_formulaComposing = false;
    bool m_editingFormula = false;
    int m_selectedChart = -1;
    SheetView *m_frozenOwner = nullptr;
    std::array<SheetView *, 3> m_frozenPanes{};
    std::array<QFrame *, 2> m_frozenLines{};
    Address m_freeze{0, 0};
};

}
