#pragma once

#include "formula/FormulaEngine.h"

#include <QPoint>
#include <QWidget>
#include <functional>
#include <utility>

class QLabel;
class QLineEdit;
class QMenu;
class QSlider;
class QTabBar;
class QTimer;
class QToolButton;
class QUndoStack;

namespace hump {

class SheetModel;
class SheetView;

class SpreadsheetEditor final : public QWidget
{
    Q_OBJECT

public:
    explicit SpreadsheetEditor(QWidget *parent = nullptr);

    const Workbook &workbook() const { return m_book; }
    const FormulaResults &results() const { return m_results; }
    QUndoStack *history() const { return m_history; }
    void setWorkbook(Workbook workbook);
    void setWorkbookPath(const QString &path);
    void clearCompatibility();
    void finishEditing();
    CellStyle currentStyle() const;
    Value currentValue() const;
    Range selection() const;
    bool showsFormulas() const;
    void showFormulas(bool show);

    void copy(bool cut = false);
    void paste();
    enum class PasteMode { All, Values, Formulas, Format, Transpose, Text };
    void pasteSpecial(PasteMode mode);
    void toggleFormatPainter();
    bool formatPainterActive() const { return !m_paintStyles.isEmpty(); }
    enum class ClearMode { Contents, Formats, Notes, All };
    void clear(ClearMode mode);
    void clearContents();
    void format(const QString &label, const std::function<void(CellStyle &)> &change);
    void setBorder(bool enabled);
    enum class BorderMode { All, None, Outside, Inside, Top, Bottom, Left, Right, TopBottom, Custom };
    void applyBorder(BorderMode mode, Border line, Border bottom = {}, QSet<int> custom = {});
    enum class BorderTool { None, Draw, Grid, Erase };
    BorderTool borderTool() const { return m_borderTool; }
    void setBorderTool(BorderTool tool, Border line = {});
    void mergeSelection();
    void mergeCells(bool center, bool across);
    void unmergeSelection();
    void fillDown();
    enum class FillDirection { Down, Up, Right, Left, Series };
    void fill(FillDirection direction);
    void appendRows();
    void dimensionSize(bool rows, bool autoFit);
    enum class SelectKind { Formulas, Constants, Blanks };
    void selectKind(SelectKind kind);
    void goToDialog();
    void trimSelection();
    void showReferences();
    void autoSum(const QString &function);
    void condition(ConditionalFormat::Kind kind);
    void clearConditions(bool wholeSheet);
    void tableStyle(const QString &theme);
    void insertTable();
    void insertPicture();
    void removePicture();
    void insertChart(std::optional<ChartKind> kind = {});
    void editChart();
    void deleteChart();
    bool hasSelectedChart() const;
    void filterSelection();
    void filterColumn(int column);
    void clearFilter();
    void removeFilter();
    void toggleFreeze();
    void setFrozenPanes(Address split);
    void editNote();
    void formatCellsDialog();
    void sortSelection(bool descending);
    void sortDialog();
    void removeDuplicates();
    void changeAxis(bool rows, bool insert);
    void hideAxis(bool rows, bool hidden);

    void addSheet();
    void renameSheet();
    void deleteSheet();
    void moveSheet(int direction);
    void hideSheet();
    void unhideSheet();
    void insertFunction(const QString &name);
    void chooseFunction();
    const QStringList &recentFunctions() const { return m_recentFunctions; }
    void traceFormula(bool dependents);
    void clearFormulaTrace();
    void checkFormulaErrors();
    void recalculate();
    void recalculateCurrentSheet();
    void insertWorkbookReference();
    void manageWorkbookLinks();
    void setGridLines(bool show);
    void setHeadings(bool show);
    void setFormulaBarVisible(bool show);
    bool formulaBarVisible() const;
    void setZoom(int percent);
    void zoomDialog();
    void zoomToSelection();
    void findReplace(bool replace);
    void goTo(const QString &reference);
    void focusGrid();

signals:
    void selectionUpdated();
    void workbookUpdated();
    void notice(const QString &message);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    static constexpr qint64 EditLimit = 200'000;
    struct CellChange { Address address; Cell previous; Cell next; };
    struct ViewPosition { QList<Range> ranges; Address current; Address focus; QPoint scroll; };
    struct ClipboardRange {
        QByteArray token;
        Range source;
        QList<Cell> cells;
        QList<CellStyle> styles;
        QList<Value> values;
        QString sheetName;
    };

    const Sheet &sheet() const { return m_book.sheets.at(m_book.active); }
    void editCell(Address address, const QString &text);
    bool editWorkbookFormula(Address address, const QString &text);
    bool refreshWorkbookLinks(const QList<int> &indices);
    bool changeWorkbookLinkSource(int index);
    void breakWorkbookLink(int index);
    void commitFormula();
    void pushChanges(const QString &label, QList<CellChange> changes);
    void pushWorkbook(const QString &label, Workbook next);
    void applyWorkbook(Workbook workbook);
    void capturePosition();
    void restorePosition();
    void updateTabs();
    void updateSelection();
    void updateWorkspace();
    void syncZoomControls();
    void switchSheet(int index);
    void activateTab(int tab);
    void flushSizes();
    void queueSize(bool rows, int index, int size);
    void showGridMenu(const QPoint &position);
    void showHeaderMenu(Qt::Orientation orientation, const QPoint &position);
    void showSheetMenu(const QPoint &position);
    void prepareContextMenu();
    bool hasClipboardRange() const;
    void addClipboardMenuActions(QMenu &menu, bool canCopy, bool canPaste);
    std::pair<int, int> visibilitySpan(bool rows, Range selection, bool hidden) const;
    Range sortRange(Range singleCellRegion = {}) const;
    void sortRows(Range range, const QList<std::pair<int, bool>> &keys, const QString &label);
    bool configureChart(SheetChart &chart, bool existing);
    void finishSelectionGesture(const QPoint &position);
    void fillFromSelection(Range source, Range destination, bool vertical);
    void updateFilteredRows();
    void rememberFunction(const QString &name);
    struct FormulaLocation { int sheet; Range range; QString detail; };
    void showFormulaLocations(const QString &title, const QList<FormulaLocation> &locations);
    int measuredRowHeight(Address address, const CellStyle &style, const Value &value) const;

    Workbook m_book;
    FormulaResults m_results;
    QStringList m_recentFunctions;
    SheetView *m_view;
    SheetModel *m_model;
    QUndoStack *m_history;
    QLineEdit *m_name;
    QLineEdit *m_formula;
    QWidget *m_formulaStrip;
    QLabel *m_stats;
    QToolButton *m_zoomText;
    QSlider *m_zoom;
    QTabBar *m_tabs;
    QWidget *m_addSheet;
    QTimer *m_resizeTimer;
    QMap<int, int> m_pendingRows;
    QMap<int, int> m_pendingColumns;
    QHash<QString, ViewPosition> m_positions;
    ClipboardRange m_clipboard;
    QList<CellStyle> m_paintStyles;
    Range m_paintSource;
    BorderTool m_borderTool = BorderTool::None;
    Border m_borderToolLine;
    QSet<int> m_filteredRows;
};

}
