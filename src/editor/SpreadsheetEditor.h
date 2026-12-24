#pragma once

#include "formula/FormulaEngine.h"
#include "model/CellInput.h"

#include <QPoint>
#include <QWidget>
#include <functional>
#include <optional>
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
    quint64 workbookEditRevision() const { return m_workbookEditRevision; }
    void setWorkbook(Workbook workbook, std::optional<FormulaResults> results = std::nullopt,
                     std::optional<QSet<int>> preparedFilter = std::nullopt);
    void setWorkbookPath(const QString &path);
    void clearCompatibility();
    bool finishEditing(bool keepRejected = false);
    bool hasUnsavedChanges() const;
    Workbook workbookForDraft() const;
    Address draftSelection() const;
    std::optional<PendingCellInput> pendingCellInput() const;
    void restoreDraftInput(Address selection, const std::optional<PendingCellInput> &input);
    CellStyle currentStyle() const;
    Value currentValue() const;
    Range selection() const;
    bool showsFormulas() const;
    void showFormulas(bool show);

    void copy(bool cut = false);
    void copyVisibleCells();
    void inputSelectionDialog();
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
    void fillRight();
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
    void manageConditions();
    void newCondition();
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
    void filterConditions(int column);
    void clearFilter();
    void removeFilter();
    void toggleFreeze();
    void setFrozenPanes(Address split);
    void editNote();
    void formatCellsDialog();
    void sortSelection(bool descending);
    void sortDialog();
    void removeDuplicates();
    void splitColumn();
    void dataValidationDialog();
    bool chooseValidationValue();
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
    void defineName();
    void manageNames();
    void editPrintSetup();
    void showPrintPreview();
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
    void modifiedChanged(bool modified);
    void draftChanged();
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
        QList<int> sourceRows;
        QList<int> sourceColumns;
        QList<CellStyle> styles;
        QList<Value> values;
        QString sheetName;
    };

    const Sheet &sheet() const { return m_book.sheets.at(m_book.active); }
    bool editCell(Address address, const QString &text);
    bool inputSelection(Address origin, const QString &text);
    std::optional<QString> resolveWorkbookFormula(Workbook &book, const QString &text, bool &unavailable);
    std::optional<bool> editWorkbookFormula(Address address, const QString &text);
    bool refreshWorkbookLinks(const QList<int> &indices);
    bool changeWorkbookLinkSource(int index);
    void breakWorkbookLink(int index);
    bool commitFormula(bool keepRejected = false, bool toSelection = false);
    void updateModifiedState();
    bool validateCellChanges(const QList<CellChange> &changes, const Workbook *working = nullptr);
    bool pushChanges(const QString &label, QList<CellChange> changes, const Workbook *working = nullptr);
    void pushWorkbook(const QString &label, Workbook next);
    void pushWorkbookCommand(const QString &label, std::function<void(bool)> apply);
    void pushFilter(const QString &label, AutoFilter next);
    void applyWorkbook(Workbook workbook);
    void capturePosition();
    void restorePosition();
    void updateTabs();
    void updateSelection();
    void updateWorkspace(std::optional<QSet<int>> preparedFilter = std::nullopt);
    void syncZoomControls();
    void switchSheet(int index);
    void activateTab(int tab);
    void flushSizes();
    void queueSize(bool rows, int index, int size);
    void showGridMenu(const QPoint &position);
    void showHeaderMenu(Qt::Orientation orientation, const QPoint &position);
    void showSheetMenu(const QPoint &position);
    void prepareContextMenu();
    void copyRange(bool cut, bool visibleOnly);
    bool hasClipboardRange() const;
    void addClipboardMenuActions(QMenu &menu, bool canCopy, bool canPaste);
    std::pair<int, int> visibilitySpan(bool rows, Range selection, bool hidden) const;
    Range sortRange(Range singleCellRegion = {}) const;
    void sortRows(Range range, const QList<std::pair<int, bool>> &keys, const QString &label);
    bool configureChart(SheetChart &chart, bool existing);
    void finishSelectionGesture(const QPoint &position);
    void fillFromSelection(Range source, Range destination, bool vertical);
    void updateFilteredRows();
    void manageConditionRules(bool create);
    void rememberFunction(const QString &name);
    bool editDefinedName(int index);
    struct FormulaLocation { int sheet; Range range; QString detail; };
    void showFormulaLocations(const QString &title, const QList<FormulaLocation> &locations);
    int measuredRowHeight(Address address, const CellStyle &style, const Value &value) const;

    Workbook m_book;
    quint64 m_workbookEditRevision = 0;
    quint64 m_nextWorkbookEditRevision = 0;
    FormulaResults m_results;
    QStringList m_recentFunctions;
    SheetView *m_view;
    SheetModel *m_model;
    QUndoStack *m_history;
    QLineEdit *m_name;
    QLineEdit *m_formula;
    QToolButton *m_validationChooser;
    QLabel *m_validationPrompt;
    QWidget *m_formulaStrip;
    QLabel *m_stats;
    QLabel *m_unsaved;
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
