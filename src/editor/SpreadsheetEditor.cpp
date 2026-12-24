#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetModel.h"
#include "editor/SheetView.h"
#include "formula/References.h"
#include "io/csv/DelimitedText.h"
#include "model/CellInput.h"
#include "model/DataValidation.h"
#include "model/NumberFormat.h"
#include "model/HomeFormats.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSlider>
#include <QTabBar>
#include <QTextBoundaryFinder>
#include <QTimer>
#include <QToolButton>
#include <QUndoStack>
#include <QUuid>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

const auto ClipboardFormat = u"application/x-hump-spreadsheet-range"_s;

QString sheetTabLabel(const QString &name)
{
    constexpr int VisibleCharacters = 10;
    QTextBoundaryFinder characters(QTextBoundaryFinder::Grapheme, name);
    for (int i = 0; i < VisibleCharacters && characters.position() < name.size(); ++i)
        characters.toNextBoundary();
    const auto end = characters.position();
    auto label = end < name.size() ? name.left(end) + u'…' : name;
    return label.replace(u"&"_s, u"&&"_s);
}

class Command final : public QUndoCommand
{
public:
    Command(const QString &label, std::function<void(bool)> apply)
        : QUndoCommand(label), m_apply(std::move(apply)) {}

    void undo() override { m_apply(false); }
    void redo() override { m_apply(true); }

private:
    std::function<void(bool)> m_apply;
};

QToolButton *button(const QString &label, const QString &description, QWidget *parent)
{
    auto *result = new QToolButton(parent);
    result->setText(label);
    result->setToolTip(description);
    result->setAccessibleName(description);
    result->setFocusPolicy(Qt::NoFocus);
    return result;
}

}

SpreadsheetEditor::SpreadsheetEditor(QWidget *parent)
    : QWidget(parent), m_book(Workbook::blank()), m_results(calculate(m_book)), m_view(new SheetView(this)),
      m_model(new SheetModel(m_book, m_results, this, [this](Address address, const QString &text, bool toSelection) {
          return toSelection ? inputSelection(address, text) : editCell(address, text);
      })), m_history(new QUndoStack(this)),
      m_name(new QLineEdit(this)), m_formula(new QLineEdit(this)), m_formulaStrip(new QWidget(this)),
      m_stats(new QLabel(this)), m_zoom(new QSlider(Qt::Horizontal, this)),
      m_tabs(new QTabBar(this)), m_resizeTimer(new QTimer(this))
{
    setObjectName(u"spreadsheet"_s);
    m_history->setUndoLimit(60);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_formulaStrip->setObjectName(u"formulaStrip"_s);
    auto *formulaLayout = new QHBoxLayout(m_formulaStrip);
    formulaLayout->setContentsMargins(12, 6, 12, 6);
    formulaLayout->setSpacing(7);
    m_name->setObjectName(u"nameBox"_s);
    m_name->setAccessibleName(uiText(u"名称框"));
    m_name->setToolTip(uiText(u"输入单元格、区域地址或定义名称"));
    m_name->setFixedWidth(104);
    m_name->setMaxLength(512);
    formulaLayout->addWidget(m_name);
    auto *apply = button(u"✓"_s, uiText(u"确认输入"), m_formulaStrip);
    auto *cancel = button(u"×"_s, uiText(u"取消输入"), m_formulaStrip);
    auto *fx = new QLabel(u"ƒx"_s, m_formulaStrip);
    fx->setObjectName(u"formulaIcon"_s);
    formulaLayout->addWidget(cancel);
    formulaLayout->addWidget(apply);
    formulaLayout->addWidget(fx);
    m_formula->setObjectName(u"formulaInput"_s);
    m_formula->setAccessibleName(uiText(u"公式栏"));
    m_formula->setMaxLength(MaxCellText);
    formulaLayout->addWidget(m_formula, 1);
    layout->addWidget(m_formulaStrip);
    m_validationPrompt = new QLabel(this);
    m_validationPrompt->setObjectName(u"validationPrompt"_s);
    m_validationPrompt->setAccessibleName(uiText(u"数据验证输入提示"));
    m_validationPrompt->setTextFormat(Qt::PlainText);
    m_validationPrompt->setWordWrap(true);
    m_validationPrompt->hide();
    layout->addWidget(m_validationPrompt);
    layout->addWidget(m_view, 1);

    auto *sheetStrip = new QWidget(this);
    sheetStrip->setObjectName(u"sheetStrip"_s);
    auto *sheetLayout = new QHBoxLayout(sheetStrip);
    sheetLayout->setContentsMargins(10, 0, 10, 0);
    sheetLayout->setSpacing(6);
    m_tabs->setObjectName(u"sheetTabs"_s);
    m_tabs->setAccessibleName(uiText(u"工作表页签"));
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->installEventFilter(this);
    m_tabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *allSheets = button(u"▤"_s, uiText(u"切换工作表"), sheetStrip);
    auto *add = button(u"＋"_s, uiText(u"新增工作表"), sheetStrip);
    m_addSheet = add;
    sheetLayout->addWidget(allSheets);
    sheetLayout->addWidget(m_tabs);
    sheetLayout->addWidget(add);
    sheetLayout->addStretch(1);
    layout->addWidget(sheetStrip);

    auto *status = new QWidget(this);
    status->setObjectName(u"statusStrip"_s);
    auto *statusLayout = new QHBoxLayout(status);
    statusLayout->setContentsMargins(13, 1, 13, 1);
    statusLayout->setSpacing(10);
    statusLayout->addWidget(m_stats, 1);
    m_unsaved = new QLabel(uiText(u"未保存的更改"), status);
    m_unsaved->setObjectName(u"unsavedChanges"_s);
    m_unsaved->hide();
    statusLayout->addWidget(m_unsaved);
    auto *minus = button(u"−"_s, uiText(u"缩小"), status);
    auto *plus = button(u"＋"_s, uiText(u"放大"), status);
    m_zoomText = button({}, uiText(u"设置工作表缩放比例"), status);
    m_zoomText->setObjectName(u"sheetZoomButton"_s);
    m_zoomText->setFocusPolicy(Qt::TabFocus);
    m_zoom->setAccessibleName(uiText(u"工作表缩放"));
    m_zoom->setRange(MinSheetZoom, MaxSheetZoom);
    m_zoom->setFixedWidth(115);
    m_zoom->setSingleStep(5);
    m_zoomText->setFixedWidth(53);
    statusLayout->addWidget(minus);
    statusLayout->addWidget(m_zoom);
    statusLayout->addWidget(plus);
    statusLayout->addWidget(m_zoomText);
    layout->addWidget(status);

    m_view->setModel(m_model);
    m_view->setFormulaInput(m_formula);
    m_resizeTimer->setSingleShot(true);
    m_resizeTimer->setInterval(150);
    connect(m_resizeTimer, &QTimer::timeout, this, &SpreadsheetEditor::flushSizes);
    connect(m_view->horizontalHeader(), &QHeaderView::sectionResized, this,
            [this](int index, int, int size) { queueSize(false, index, size); });
    connect(m_view->verticalHeader(), &QHeaderView::sectionResized, this,
            [this](int index, int, int size) { queueSize(true, index, size); });
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { updateSelection(); });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { updateSelection(); });
    connect(m_history, &QUndoStack::cleanChanged, this, &SpreadsheetEditor::updateModifiedState);
    connect(m_history, &QUndoStack::indexChanged, this, &SpreadsheetEditor::updateModifiedState);
    connect(m_view, &SheetView::cellDraftChanged, this, &SpreadsheetEditor::updateModifiedState);
    connect(m_formula, &QLineEdit::textChanged, this, &SpreadsheetEditor::updateModifiedState);
    connect(m_view, &SheetView::clearRequested, this, &SpreadsheetEditor::clearContents);
    connect(m_view, &SheetView::chartSelectionChanged, this, &SpreadsheetEditor::selectionUpdated);
    connect(m_view, &SheetView::editChartRequested, this, &SpreadsheetEditor::editChart);
    connect(m_view, &SheetView::deleteChartRequested, this, &SpreadsheetEditor::deleteChart);
    connect(m_view, &SheetView::selectionGestureFinished, this, &SpreadsheetEditor::finishSelectionGesture);
    connect(m_view, &SheetView::fillRequested, this, &SpreadsheetEditor::fillFromSelection);
    connect(m_view, &SheetView::cancelToolRequested, this, [this] {
        m_paintStyles.clear();
        setBorderTool(BorderTool::None);
        m_clipboard.sheetName.clear();
    });
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        const auto *data = QApplication::clipboard()->mimeData();
        if (!data || data->data(ClipboardFormat) != m_clipboard.token) {
            m_clipboard = {};
            m_view->setClipboardOutline({});
        }
    });
    connect(m_view, &SheetView::contextMenuPreparing, this, &SpreadsheetEditor::prepareContextMenu);
    connect(m_view, &SheetView::gridMenuRequested, this, &SpreadsheetEditor::showGridMenu);
    connect(m_view, &SheetView::filterColumnRequested, this, &SpreadsheetEditor::filterColumn);
    connect(m_view, &SheetView::headerMenuRequested, this, &SpreadsheetEditor::showHeaderMenu);
    connect(m_name, &QLineEdit::returnPressed, this, [this] { goTo(m_name->text()); });
    m_validationChooser = button(u"▾"_s, uiText(u"选择列表值"), m_formulaStrip);
    formulaLayout->addWidget(m_validationChooser);
    connect(m_validationChooser, &QToolButton::clicked, this, &SpreadsheetEditor::chooseValidationValue);
    connect(m_formula, &QLineEdit::editingFinished, this, [this] { commitFormula(); });
    connect(m_view, &SheetView::formulaCommitRequested, this, [this] { commitFormula(); });
    connect(m_view, &SheetView::formulaSelectionCommitRequested, this, [this] {
        if (commitFormula(true, true))
            focusGrid();
    });
    auto *escape = new QAction(m_formula);
    escape->setShortcut(QKeySequence(Qt::Key_Escape));
    escape->setShortcutContext(Qt::WidgetShortcut);
    m_formula->addAction(escape);
    const auto cancelFormula = [this] {
        m_formula->setModified(false);
        updateSelection();
        updateModifiedState();
        focusGrid();
    };
    connect(escape, &QAction::triggered, this, cancelFormula);
    connect(cancel, &QToolButton::clicked, this, cancelFormula);
    connect(apply, &QToolButton::clicked, this, [this] { commitFormula(); focusGrid(); });
    connect(m_tabs, &QTabBar::currentChanged, this, &SpreadsheetEditor::activateTab);
    connect(m_tabs, &QTabBar::tabBarDoubleClicked, this, [this](int tab) {
        if (tab >= 0) {
            activateTab(tab);
            renameSheet();
        }
    });
    connect(add, &QToolButton::clicked, this, &SpreadsheetEditor::addSheet);
    connect(allSheets, &QToolButton::clicked, this, [this, allSheets] {
        QMenu menu(this);
        for (int i = 0; i < m_book.sheets.size(); ++i) {
            if (m_book.sheets.at(i).visibility != Sheet::Visible)
                continue;
            auto *action = menu.addAction(m_book.sheets.at(i).name, this, [this, i] { switchSheet(i); });
            action->setCheckable(true);
            action->setChecked(i == m_book.active);
        }
        menu.exec(allSheets->mapToGlobal(QPoint(0, allSheets->height())));
    });
    auto *filterShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L), m_view);
    filterShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(filterShortcut, &QShortcut::activated, this, [this] {
        if (sheet().filter.range.isValid())
            removeFilter();
        else
            filterSelection();
    });
    auto *columnMenuShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Down), m_view);
    columnMenuShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(columnMenuShortcut, &QShortcut::activated, this, [this] {
        if (!chooseValidationValue())
            filterColumn(m_view->currentAddress().column);
    });
    connect(m_zoom, &QSlider::valueChanged, this, &SpreadsheetEditor::setZoom);
    connect(m_zoomText, &QToolButton::clicked, this, &SpreadsheetEditor::zoomDialog);
    connect(minus, &QToolButton::clicked, this, [this] { setZoom(sheet().zoom - 10); });
    connect(plus, &QToolButton::clicked, this, [this] { setZoom(sheet().zoom + 10); });

    updateWorkspace();
    m_view->selectRange({{0, 0}, {0, 0}});
    focusGrid();
}

void SpreadsheetEditor::setWorkbook(Workbook workbook, std::optional<FormulaResults> results,
                                    std::optional<QSet<int>> preparedFilter)
{
    finishEditing();
    m_history->clear();
    m_workbookEditRevision = 0;
    m_nextWorkbookEditRevision = 0;
    m_positions.clear();
    m_clipboard.sheetName.clear();
    for (auto &style : m_clipboard.styles)
        style.originalFormatIndex = -1;
    m_paintStyles.clear();
    setBorderTool(BorderTool::None);
    m_book = std::move(workbook);
    m_results = results ? std::move(*results) : calculate(m_book);
    updateWorkspace(std::move(preparedFilter));
    restorePosition();
    focusGrid();
}

void SpreadsheetEditor::clearCompatibility()
{
    m_book.compatibility.clear();
}

void SpreadsheetEditor::setWorkbookPath(const QString &path)
{
    m_book.filePath = path;
}

bool SpreadsheetEditor::finishEditing(bool keepRejected)
{
    if (keepRejected && m_view->isComposing()) {
        QApplication::inputMethod()->commit();
        if (m_view->isComposing()) {
            emit notice(uiText(u"请先完成当前的输入。"));
            return false;
        }
    }
    if (!m_view->finishEditing(keepRejected))
        return false;
    const bool accepted = commitFormula(keepRejected);
    flushSizes();
    return !keepRejected || accepted;
}

bool SpreadsheetEditor::hasUnsavedChanges() const
{
    return !m_book.protectedDocument && (!m_history->isClean() || m_view->hasCellDraft()
        || m_formula->isModified() || !m_pendingRows.isEmpty() || !m_pendingColumns.isEmpty());
}

Workbook SpreadsheetEditor::workbookForDraft() const
{
    auto book = m_book;
    if (!m_pendingRows.isEmpty() || !m_pendingColumns.isEmpty()) {
        auto &target = book.sheets[book.active];
        target.rowHeights.insert(m_pendingRows);
        target.columnWidths.insert(m_pendingColumns);
    }
    return book;
}

Address SpreadsheetEditor::draftSelection() const
{
    return m_view->currentAddress();
}

std::optional<PendingCellInput> SpreadsheetEditor::pendingCellInput() const
{
    if (auto input = m_view->pendingCellInput())
        return input;
    const auto address = m_view->currentAddress();
    if (m_formula->isModified() && address.isValid())
        return PendingCellInput{address, m_formula->text(), m_formula->cursorPosition(), false};
    return std::nullopt;
}

void SpreadsheetEditor::restoreDraftInput(Address selection, const std::optional<PendingCellInput> &input)
{
    const auto address = input ? input->address : selection;
    if (address.isValid())
        m_view->selectRange({address, address});
    if (!input)
        return;
    if (input->inlineEditor && m_view->restoreCellInput(*input))
        return;
    if (!formulaBarVisible())
        setFormulaBarVisible(true);
    m_formula->setFocus();
    m_formula->setText(input->text);
    m_formula->setModified(true);
    m_formula->setCursorPosition(input->cursor);
    updateModifiedState();
}

void SpreadsheetEditor::updateModifiedState()
{
    const bool modified = hasUnsavedChanges();
    if (m_unsaved->isHidden() == modified) {
        m_unsaved->setVisible(modified);
        emit modifiedChanged(modified);
    }
    emit draftChanged();
}

CellStyle SpreadsheetEditor::currentStyle() const
{
    return m_model->displayStyle(sheet().anchor(m_view->currentAddress()));
}

Value SpreadsheetEditor::currentValue() const
{
    const auto address = sheet().anchor(m_view->currentAddress());
    return calculatedValue(sheet().cell(address), m_results, m_book.active, address);
}

Range SpreadsheetEditor::selection() const
{
    auto range = m_view->selectedRange();
    if (range.isValid() && range.first == range.last) {
        if (const auto *merge = sheet().mergeAt(range.first))
            return *merge;
    }
    return range;
}

bool SpreadsheetEditor::editCell(Address address, const QString &text)
{
    if (m_book.protectedDocument || !address.isValid())
        return false;
    address = sheet().anchor(address);
    const auto previous = sheet().cell(address);
    if (cellInputText(m_book, previous) == text)
        return true;
    if (text.startsWith(u'=') && text.contains(u'[')
        && numberFormatKind(m_book.style(previous.style).numberFormat) != NumberFormatKind::Text) {
        if (const auto edited = editWorkbookFormula(address, text))
            return *edited;
    }
    const auto next = inputCell(m_book, previous, text);
    const auto &style = m_book.style(next.style);
    if ((style.wrap || style.rotation) && next.formula.isEmpty()) {
        const int height = measuredRowHeight(address, style, next.value);
        if (height > sheet().rowHeights.value(address.row, sheet().defaultRowHeight)) {
            if (!validateCellChanges({{address, previous, next}})) {
                updateSelection();
                return false;
            }
            auto nextBook = m_book;
            auto &target = nextBook.sheets[nextBook.active];
            target.setCell(address, next);
            target.rowHeights.insert(address.row, height);
            pushWorkbook(uiText(u"编辑单元格"), std::move(nextBook));
            return true;
        }
    }
    return pushChanges(uiText(u"编辑单元格"), {{address, previous, next}});
}

void SpreadsheetEditor::inputSelectionDialog()
{
    if (m_book.protectedDocument || !finishEditing(true))
        return;
    const auto address = sheet().anchor(m_view->currentAddress());
    if (!address.isValid())
        return;
    bool accepted = false;
    const auto text = QInputDialog::getText(this, uiText(u"批量输入"), uiText(u"输入选区要使用的值或公式："),
                                           QLineEdit::Normal, cellInputText(m_book, sheet().cell(address)), &accepted);
    if (accepted)
        inputSelection(address, text);
}

bool SpreadsheetEditor::inputSelection(Address origin, const QString &text)
{
    if (m_book.protectedDocument || !origin.isValid())
        return false;
    const auto ranges = m_view->selectedRanges();
    const auto *merge = sheet().mergeAt(origin);
    if (ranges.size() == 1 && (ranges.first().size() == 1 || (merge && ranges.first() == *merge))) {
        if (m_filteredRows.contains(origin.row)) {
            emit notice(uiText(u"所选区域没有可见单元格。"));
            return false;
        }
        return editCell(origin, text);
    }

    qint64 count = 0;
    for (const auto &range : ranges) {
        count += range.size();
        if (count > EditLimit || sheet().intersectsMerge(range)) {
            emit notice(uiText(u"批量输入最多支持 200,000 个单元格，选区不能包含合并单元格。"));
            return false;
        }
    }

    auto working = m_book;
    QList<CellChange> changes;
    changes.reserve(count);
    QSet<CellKey> visited;
    QMap<int, int> rowHeights;
    const bool formula = text.startsWith(u'=') && text.size() > 1;
    bool resolveExternal = formula && text.contains(u'[');
    bool unavailable = false;
    auto formulaText = text;
    for (const auto &range : ranges) {
        for (int row = range.first.row; row <= range.last.row; ++row) {
            if (m_filteredRows.contains(row))
                continue;
            for (int column = range.first.column; column <= range.last.column; ++column) {
                const Address at{row, column};
                if (ranges.size() > 1) {
                    if (visited.contains(at.key()))
                        continue;
                    visited.insert(at.key());
                }
                const auto previous = sheet().cell(at);
                auto entry = text;
                if (formula && numberFormatKind(m_book.style(previous.style).numberFormat) != NumberFormatKind::Text) {
                    if (resolveExternal) {
                        const auto resolved = resolveWorkbookFormula(working, text, unavailable);
                        if (!resolved)
                            return false;
                        formulaText = *resolved;
                        resolveExternal = false;
                    }
                    entry = u'=' + shiftFormula(formulaText.sliced(1), row - origin.row, column - origin.column);
                }
                auto next = inputCell(working, previous, entry);
                if (previous == next)
                    continue;
                const auto &style = working.style(next.style);
                if ((style.wrap || style.rotation) && next.formula.isEmpty()) {
                    const int existing = rowHeights.value(row, sheet().rowHeights.value(row, sheet().defaultRowHeight));
                    const int height = measuredRowHeight(at, style, next.value);
                    if (height > existing)
                        rowHeights.insert(row, height);
                }
                changes.append({at, previous, std::move(next)});
            }
        }
    }

    const auto label = uiText(u"批量输入");
    if (rowHeights.isEmpty() && working.links.size() == m_book.links.size()) {
        if (!pushChanges(label, std::move(changes), &working))
            return false;
    } else {
        if (!validateCellChanges(changes, &working))
            return false;
        auto &target = working.sheets[working.active];
        for (auto &change : changes)
            target.setCell(change.address, std::move(change.next));
        target.rowHeights.insert(rowHeights);
        pushWorkbook(label, std::move(working));
    }
    if (unavailable)
        emit notice(uiText(u"无法读取源文件。可在「工作簿链接」中刷新或更改源。"));
    return true;
}

bool SpreadsheetEditor::commitFormula(bool keepRejected, bool toSelection)
{
    if (!toSelection && !m_formula->isModified())
        return true;
    const auto draft = m_formula->text();
    const auto cursor = m_formula->cursorPosition();
    const auto start = m_formula->selectionStart();
    const int length = int(m_formula->selectedText().size());
    m_formula->setModified(false);
    const auto address = m_view->currentAddress();
    const bool accepted = toSelection ? inputSelection(address, draft) : editCell(address, draft);
    if (!accepted && keepRejected) {
        m_formula->setFocus();
        m_formula->setText(draft);
        m_formula->setModified(true);
        if (start >= 0)
            m_formula->setSelection(start, length);
        else
            m_formula->setCursorPosition(cursor);
    } else if (accepted && toSelection) {
        updateSelection();
    }
    updateModifiedState();
    return accepted;
}

bool SpreadsheetEditor::pushChanges(const QString &label, QList<CellChange> changes, const Workbook *working)
{
    changes.removeIf([](const CellChange &change) { return change.previous == change.next; });
    if (changes.isEmpty())
        return true;
    if (!validateCellChanges(changes, working)) {
        updateSelection();
        return false;
    }
    if (working)
        m_book.styles = working->styles;
    const bool changesValues = std::any_of(changes.cbegin(), changes.cend(), [](const CellChange &change) {
        return change.previous.value != change.next.value || change.previous.formula != change.next.formula
            || change.previous.savedResult != change.next.savedResult;
    });
    const int index = m_book.active;
    m_history->push(new Command(label, [this, index, changesValues, changes = std::move(changes)](bool redo) {
        auto &target = m_book.sheets[index];
        for (const auto &change : changes)
            target.setCell(change.address, redo ? change.next : change.previous);
        if (changesValues) {
            clearFormulaTrace();
            m_results = calculate(m_book);
            updateFilteredRows();
        }
        if (m_book.active == index) {
            m_model->refresh();
            updateSelection();
        } else if (m_book.sheets.at(index).visibility == Sheet::Visible) {
            switchSheet(index);
        } else {
            m_model->refresh();
            updateSelection();
        }
    }));
    return true;
}

void SpreadsheetEditor::pushWorkbook(const QString &label, Workbook next)
{
    pushWorkbookCommand(label, [this, old = m_book, next = std::move(next)](bool redo) {
        applyWorkbook(redo ? next : old);
    });
}

void SpreadsheetEditor::pushWorkbookCommand(const QString &label, std::function<void(bool)> apply)
{
    const auto previousRevision = m_workbookEditRevision;
    const auto nextRevision = ++m_nextWorkbookEditRevision;
    m_history->push(new Command(label, [this, apply = std::move(apply), previousRevision, nextRevision](bool redo) {
        m_workbookEditRevision = redo ? nextRevision : previousRevision;
        apply(redo);
    }));
}

void SpreadsheetEditor::pushFilter(const QString &label, AutoFilter next)
{
    if (sheet().filter == next)
        return;
    const int index = m_book.active;
    pushWorkbookCommand(label, [this, index, old = sheet().filter, next = std::move(next)](bool redo) {
        auto &target = m_book.sheets[index];
        target.filter = redo ? next : old;
        // Formulas reference cell values, independent of AutoFilter visibility.
        if (m_book.active == index) {
            m_filteredRows = filteredRows(target, m_results, index, {}, m_book.date1904);
            m_view->applyGeometry(target, m_filteredRows);
            updateSelection();
            emit workbookUpdated();
        } else if (target.visibility == Sheet::Visible) {
            switchSheet(index);
        }
    });
}

void SpreadsheetEditor::applyWorkbook(Workbook workbook)
{
    capturePosition();
    // Format indices and compatibility state belong to the open file across undo/redo.
    workbook.compatibility = m_book.compatibility;
    workbook.filePath = m_book.filePath;
    if (workbook.styles.size() < m_book.styles.size())
        workbook.styles = m_book.styles;
    for (auto &target : workbook.sheets) {
        const int previous = m_book.sheetIndex(target.name);
        if (previous >= 0)
            target.zoom = m_book.sheets.at(previous).zoom;
    }
    m_book = std::move(workbook);
    m_results = calculate(m_book);
    updateWorkspace();
    restorePosition();
}

void SpreadsheetEditor::capturePosition()
{
    const auto current = m_view->currentAddress();
    if (!current.isValid())
        return;
    m_positions.insert(sheet().name, {m_view->selectedRanges(), current, m_view->selectionFocus(),
        {m_view->horizontalScrollBar()->value(), m_view->verticalScrollBar()->value()}});
}

void SpreadsheetEditor::restorePosition()
{
    const auto position = m_positions.value(sheet().name);
    const auto first = position.current.isValid() ? position.current : Address{0, 0};
    if (position.ranges.isEmpty()) {
        m_view->selectRange({first, first});
    } else {
        m_view->selectRanges(position.ranges, first, position.focus);
    }
    m_view->horizontalScrollBar()->setValue(position.scroll.x());
    m_view->verticalScrollBar()->setValue(position.scroll.y());
    updateSelection();
}

void SpreadsheetEditor::updateTabs()
{
    const QSignalBlocker blocker(m_tabs);
    while (m_tabs->count())
        m_tabs->removeTab(0);
    for (int index = 0; index < m_book.sheets.size(); ++index) {
        const auto &sheet = m_book.sheets.at(index);
        if (sheet.visibility != Sheet::Visible)
            continue;
        const auto tab = m_tabs->addTab(sheetTabLabel(sheet.name));
        m_tabs->setTabToolTip(tab, sheet.name);
        m_tabs->setTabData(tab, index);
        if (index == m_book.active)
            m_tabs->setCurrentIndex(tab);
    }
}

void SpreadsheetEditor::updateSelection()
{
    const auto address = sheet().anchor(m_view->currentAddress());
    if (!address.isValid()) {
        m_validationPrompt->hide();
        return;
    }
    const auto range = selection();
    const auto *validation = validationAt(sheet(), address);
    const auto prompt = validation && validation->showPrompt
        ? QStringList{validation->promptTitle, validation->prompt}.join(u'\n').trimmed() : QString{};
    m_validationPrompt->setText(prompt);
    m_validationPrompt->setVisible(!prompt.isEmpty());
    m_validationChooser->setVisible(validation && validation->type == u"list" && validation->dropdown);
    m_validationChooser->setEnabled(!m_book.protectedDocument);
    if (!m_name->hasFocus())
        m_name->setText(range.isValid() && range.size() > 1 ? range.name() : address.name());
    if (!m_formula->isModified())
        m_formula->setText(cellInputText(m_book, sheet().cell(address)));

    qint64 count = 0;
    qint64 numberCount = 0;
    double sum = 0;
    const auto ranges = m_view->selectedRanges();
    if (range.size() > 1 || ranges.size() > 1) {
        for (const auto &item : ranges) {
            forEachCell(sheet(), item, [&](Address at, const Cell &cell) {
                const auto value = calculatedValue(cell, m_results, m_book.active, at);
                if (value.type != Value::Blank)
                    ++count;
                if (value.type == Value::Number) {
                    ++numberCount;
                    sum += value.number;
                }
            });
        }
    }
    QString status = m_book.protectedDocument ? uiText(u"只读") : address.name();
    if (count)
        status += uiText(u"    计数 %1").arg(count);
    if (numberCount)
        status += uiText(u"    平均值 %1    求和 %2").arg(QString::number(sum / numberCount, 'g', 10),
                                                   QString::number(sum, 'g', 10));
    m_stats->setTextFormat(Qt::PlainText);
    m_stats->setText(status);
    emit selectionUpdated();
}

void SpreadsheetEditor::updateWorkspace(std::optional<QSet<int>> preparedFilter)
{
    clearFormulaTrace();
    m_view->selectChart();
    updateTabs();
    m_filteredRows = preparedFilter ? std::move(*preparedFilter) : filteredRows(sheet(), m_results, m_book.active, {}, m_book.date1904);
    m_view->applyGeometry(sheet(), m_filteredRows);
    m_view->setClipboardOutline(m_clipboard.sheetName == sheet().name ? m_clipboard.source : Range{});
    m_addSheet->setEnabled(!m_book.protectedDocument);
    m_formula->setReadOnly(m_book.protectedDocument);
    m_model->refresh();
    syncZoomControls();
    updateSelection();
    updateModifiedState();
    emit workbookUpdated();
}

void SpreadsheetEditor::switchSheet(int index)
{
    if (index == m_book.active || !m_book.isSheetVisible(index))
        return;
    finishEditing();
    capturePosition();
    m_book.setActiveSheet(index);
    updateWorkspace();
    restorePosition();
}

void SpreadsheetEditor::activateTab(int tab)
{
    if (tab >= 0)
        switchSheet(m_tabs->tabData(tab).toInt());
}

void SpreadsheetEditor::copy(bool cut)
{
    copyRange(cut, !cut && sheet().filter.range.isValid() && sheet().filter.isActive());
}

void SpreadsheetEditor::copyVisibleCells()
{
    copyRange(false, true);
}

void SpreadsheetEditor::copyRange(bool cut, bool visibleOnly)
{
    if ((cut && m_book.protectedDocument) || !finishEditing(true))
        return;
    const auto range = selection();
    const auto invalidSize = [this] {
        emit notice(uiText(u"请选择一个连续区域，最多复制 200,000 个单元格。"));
    };
    if (!range.isValid() || (!visibleOnly && range.size() > EditLimit)) {
        invalidSize();
        return;
    }
    ClipboardRange clipboard{.token = QUuid::createUuid().toByteArray(), .source = range, .styles = m_book.styles};
    clipboard.sheetName = sheet().name;
    for (int column = range.first.column; column <= range.last.column; ++column) {
        if (!visibleOnly || !sheet().hiddenColumns.contains(column))
            clipboard.sourceColumns.append(column);
    }
    if (!clipboard.sourceColumns.isEmpty()) {
        for (int row = range.first.row; row <= range.last.row; ++row) {
            if (visibleOnly && (m_filteredRows.contains(row) || sheet().hiddenRows.contains(row)))
                continue;
            clipboard.sourceRows.append(row);
            if (qint64(clipboard.sourceRows.size()) * clipboard.sourceColumns.size() > EditLimit) {
                invalidSize();
                return;
            }
        }
    }
    if (clipboard.sourceRows.isEmpty()) {
        emit notice(uiText(u"所选区域没有可见单元格。"));
        return;
    }

    TextRows rows;
    rows.reserve(clipboard.sourceRows.size());
    const auto count = clipboard.sourceRows.size() * clipboard.sourceColumns.size();
    clipboard.cells.reserve(count);
    clipboard.values.reserve(count);
    for (const int row : clipboard.sourceRows) {
        QStringList fields;
        fields.reserve(clipboard.sourceColumns.size());
        for (const int column : clipboard.sourceColumns) {
            const Address address{row, column};
            const auto cell = sheet().cell(address);
            const auto value = calculatedValue(cell, m_results, m_book.active, address);
            fields.append(displayValue(value, m_book.style(cell.style), m_book.date1904));
            clipboard.cells.append(cell);
            clipboard.values.append(value);
        }
        rows.append(std::move(fields));
    }
    auto *mime = new QMimeData;
    mime->setText(writeDelimited(rows, u'\t'));
    mime->setData(ClipboardFormat, clipboard.token);
    m_clipboard = std::move(clipboard);
    QApplication::clipboard()->setMimeData(mime);
    m_view->setClipboardOutline(range);
    if (cut)
        clearContents();
}

void SpreadsheetEditor::paste()
{
    pasteSpecial(PasteMode::All);
}

void SpreadsheetEditor::pasteSpecial(PasteMode mode)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto address = sheet().anchor(m_view->currentAddress());
    const auto *mime = QApplication::clipboard()->mimeData();
    if (!address.isValid() || !mime || !mime->hasText())
        return;
    const bool internal = mode != PasteMode::Text && hasClipboardRange();
    if (!internal && (mode == PasteMode::Formulas || mode == PasteMode::Format)) {
        emit notice(uiText(u"请先在当前应用中复制单元格。"));
        return;
    }
    TextRows rows;
    QString error;
    if (!internal && !parseDelimited(mime->text(), u'\t', rows, error, EditLimit)) {
        emit notice(error);
        return;
    }
    const bool transpose = mode == PasteMode::Transpose;
    int height = internal ? int(m_clipboard.sourceRows.size()) : int(rows.size());
    int width = internal ? int(m_clipboard.sourceColumns.size()) : 0;
    if (!internal) {
        for (const auto &row : rows)
            width = qMax(width, int(row.size()));
    }
    const int sourceWidth = width;
    if (transpose)
        std::swap(height, width);
    if (!height || !width || qint64(height) * width > EditLimit)
        return;
    const Range target{address, {address.row + height - 1, address.column + width - 1}};
    if (!target.isValid()) {
        emit notice(uiText(u"粘贴区域超出工作表范围。"));
        return;
    }
    if (target.size() > 1 && sheet().intersectsMerge(target)) {
        emit notice(uiText(u"粘贴区域包含合并单元格。请先拆分合并区域。"));
        return;
    }
    QList<CellChange> changes;
    for (int r = 0; r < height; ++r) {
        for (int c = 0; c < width; ++c) {
            const int sourceRow = transpose ? c : r;
            const int sourceColumn = transpose ? r : c;
            const Address to{address.row + r, address.column + c};
            const auto before = sheet().cell(to);
            auto after = before;
            if (internal) {
                const int offset = sourceRow * sourceWidth + sourceColumn;
                const auto &copied = m_clipboard.cells.at(offset);
                if (mode != PasteMode::Formulas && mode != PasteMode::Values)
                    after.style = m_book.registerStyle(m_clipboard.styles.at(copied.style));
                if (mode == PasteMode::Values) {
                    after.value = m_clipboard.values.at(offset);
                    after.formula.clear();
                    after.savedResult = {};
                } else if (mode != PasteMode::Format) {
                    after.value = copied.value;
                    after.formula = copied.formula;
                    after.savedResult = {};
                    if (mode != PasteMode::Formulas && !copied.noteAuthor.startsWith(u"tc=")) {
                        after.note = copied.note;
                        after.noteAuthor = copied.noteAuthor;
                    }
                    if (!after.formula.isEmpty())
                        after.formula = shiftFormula(after.formula, to.row - m_clipboard.sourceRows.at(sourceRow),
                                                     to.column - m_clipboard.sourceColumns.at(sourceColumn));
                }
            } else if (sourceColumn < rows.at(sourceRow).size()) {
                auto text = rows.at(sourceRow).at(sourceColumn);
                if (mode == PasteMode::Values && text.startsWith(u'='))
                    text.prepend(u'\'');
                after = inputCell(m_book, before, text);
            } else {
                continue;
            }
            changes.append({to, before, after});
        }
    }
    if (pushChanges(uiText(u"粘贴"), std::move(changes)))
        m_view->selectRange(target);
}

void SpreadsheetEditor::clearContents()
{
    clear(ClearMode::Contents);
}

void SpreadsheetEditor::clear(ClearMode mode)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    QList<CellChange> changes;
    QSet<CellKey> visited;
    auto areas = m_view->selectedRanges();
    for (auto &range : areas) {
        if (range.size() == 1) {
            const auto anchor = sheet().anchor(range.first);
            range = {anchor, anchor};
        }
        forEachCell(sheet(), range, [&](Address address, const Cell &cell) {
            if (visited.contains(address.key()))
                return;
            visited.insert(address.key());
            auto next = cell;
            if (mode == ClearMode::All || mode == ClearMode::Contents) {
                next.value = {};
                next.formula.clear();
                next.savedResult = {};
            }
            if (mode == ClearMode::All || mode == ClearMode::Notes) {
                next.note.clear();
                next.noteAuthor.clear();
                next.comments.clear();
            }
            if (mode == ClearMode::All || mode == ClearMode::Formats)
                next.style = sheet().inheritedStyle(address);
            changes.append({address, cell, next});
        });
    }
    if (mode == ClearMode::All || mode == ClearMode::Formats) {
        const auto rules = conditionsOutside(sheet().conditionalFormats, areas);
        if (rules != sheet().conditionalFormats) {
            auto next = m_book;
            auto &target = next.sheets[next.active];
            target.conditionalFormats = rules;
            for (auto &change : changes)
                target.setCell(change.address, std::move(change.next));
            pushWorkbook(uiText(u"清除单元格"), std::move(next));
            return;
        }
    }
    pushChanges(uiText(u"清除单元格"), std::move(changes));
}

void SpreadsheetEditor::format(const QString &label, const std::function<void(CellStyle &)> &change)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto ranges = m_view->selectedRanges();
    qint64 count = 0;
    for (auto &range : ranges) {
        if (range.size() == 1) {
            if (const auto *merge = sheet().mergeAt(range.first))
                range = *merge;
        }
        count += range.size();
    }
    if (!count || count > EditLimit) {
        emit notice(uiText(u"最多可设置 200,000 个单元格的格式。"));
        return;
    }
    QHash<int, int> formatted;
    QSet<CellKey> visited;
    QMap<int, int> heights;
    QList<CellChange> changes;
    for (const auto &range : ranges) {
        for (int row = range.first.row; row <= range.last.row; ++row) {
            for (int column = range.first.column; column <= range.last.column; ++column) {
                const Address address{row, column};
                if (visited.contains(address.key()))
                    continue;
                visited.insert(address.key());
                const auto before = sheet().cell(address);
                auto after = before;
                if (!formatted.contains(before.style)) {
                    auto style = m_book.style(before.style);
                    change(style);
                    formatted.insert(before.style, m_book.registerStyle(style));
                }
                after.style = formatted.value(before.style);
                const auto &oldStyle = m_book.style(before.style);
                const auto &newStyle = m_book.style(after.style);
                if ((!oldStyle.wrap && newStyle.wrap) || oldStyle.rotation != newStyle.rotation
                    || oldStyle.pointSize < newStyle.pointSize || (!oldStyle.doubleUnderline && newStyle.doubleUnderline)) {
                    const auto value = calculatedValue(before, m_results, m_book.active, address);
                    const auto height = measuredRowHeight(address, newStyle, value);
                    const auto baseline = heights.value(row, sheet().rowHeights.value(row, sheet().defaultRowHeight));
                    if (height > baseline)
                        heights.insert(row, height);
                }
                changes.append({address, before, after});
            }
        }
    }
    if (!heights.isEmpty()) {
        auto next = m_book;
        auto &target = next.sheets[next.active];
        target.rowHeights.insert(heights);
        for (auto &change : changes)
            target.setCell(change.address, std::move(change.next));
        pushWorkbook(label, std::move(next));
        return;
    }
    pushChanges(label, std::move(changes));
}

void SpreadsheetEditor::setBorder(bool enabled)
{
    applyBorder(enabled ? BorderMode::All : BorderMode::None, {u"thin"_s, QColor(u"#638579"_s)});
}

void SpreadsheetEditor::mergeSelection()
{
    mergeCells(false, false);
}

void SpreadsheetEditor::mergeCells(bool center, bool across)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto range = selection();
    if (range.size() < 2)
        return;
    if (range.size() > EditLimit) {
        emit notice(uiText(u"合并区域过大。"));
        return;
    }
    if (across && range.first.column == range.last.column)
        return;
    auto next = m_book;
    auto &target = next.sheets[next.active];
    const auto combine = [&](Range area) {
        switch (target.mergeCells(area)) {
        case Sheet::MergeResult::Merged:
            if (center) {
                auto cell = target.cell(area.first);
                auto style = next.style(cell.style);
                style.horizontal = Qt::AlignHCenter;
                cell.style = next.registerStyle(style);
                target.setCell(area.first, std::move(cell));
            }
            return true;
        case Sheet::MergeResult::Overlap:
            emit notice(uiText(u"选区包含已有的合并区域。"));
            return false;
        case Sheet::MergeResult::Occupied:
            emit notice(uiText(u"请先清空选区内左上角以外的内容，再合并单元格。"));
            return false;
        case Sheet::MergeResult::InvalidRange:
            return false;
        }
        return false;
    };
    if (across) {
        for (int row = range.first.row; row <= range.last.row; ++row) {
            if (!combine({{row, range.first.column}, {row, range.last.column}}))
                return;
        }
    } else if (!combine(range)) {
        return;
    }
    pushWorkbook(uiText(u"合并单元格"), std::move(next));
}

void SpreadsheetEditor::unmergeSelection()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto range = selection();
    if (!range.isValid())
        return;
    auto next = m_book;
    if (next.sheets[next.active].unmerge(range))
        pushWorkbook(uiText(u"拆分单元格"), std::move(next));
}

void SpreadsheetEditor::fillDown()
{
    fill(FillDirection::Down);
}

void SpreadsheetEditor::fillRight()
{
    fill(FillDirection::Right);
}

Range SpreadsheetEditor::sortRange(Range singleCellRegion) const
{
    auto range = selection();
    const auto filter = sheet().filter.range;
    if (filter.isValid() && range.isValid() && filter.contains(range.first) && filter.contains(range.last)) {
        range = filter;
        ++range.first.row;
    } else if (range.size() == 1) {
        const auto table = std::find_if(sheet().tables.cbegin(), sheet().tables.cend(), [&](const StyledTable &item) {
            return item.range.contains(range.first);
        });
        if (table == sheet().tables.cend()) {
            range = singleCellRegion.isValid() ? singleCellRegion : currentRegion(sheet(), range.first);
        } else {
            range = table->range;
            range.first.row += int(table->header);
        }
    }
    return range;
}

void SpreadsheetEditor::sortSelection(bool descending)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto range = sortRange();
    if (!range.isValid()) {
        emit notice(uiText(u"请选择要排序的连续数据区域。"));
        return;
    }
    const int column = qBound(range.first.column, m_view->currentAddress().column, range.last.column);
    sortRows(range, {{column, descending}}, descending ? uiText(u"降序排序") : uiText(u"升序排序"));
}

void SpreadsheetEditor::sortRows(Range range, const QList<std::pair<int, bool>> &keys, const QString &label)
{
    if (!range.isValid() || range.size() > EditLimit || range.first.row == range.last.row) {
        emit notice(uiText(u"请选择要排序的连续数据区域，表头可留在选区外。"));
        return;
    }
    if (sheet().intersectsMerge(range)) {
        emit notice(uiText(u"排序区域包含合并单元格。"));
        return;
    }
    struct Row { int index; QList<Value> values; };
    QList<Row> rows;
    for (int row = range.first.row; row <= range.last.row; ++row) {
        Row entry{row, {}};
        for (const auto &key : keys) {
            const Address address{row, key.first};
            entry.values.append(calculatedValue(sheet().cell(address), m_results, m_book.active, address));
        }
        rows.append(std::move(entry));
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) {
        for (int i = 0; i < keys.size(); ++i) {
            const auto &x = a.values.at(i);
            const auto &y = b.values.at(i);
            int order = 0;
            if (x.type != y.type) {
                if (x.type == Value::Blank || y.type == Value::Blank)
                    return y.type == Value::Blank;
                order = x.type < y.type ? -1 : 1;
            } else if (x.type == Value::Number || x.type == Value::Boolean) {
                order = (x.number > y.number) - (x.number < y.number);
            } else {
                order = x.text.compare(y.text, Qt::CaseInsensitive);
            }
            if (order)
                return keys.at(i).second ? order > 0 : order < 0;
        }
        return false;
    });
    QList<CellChange> changes;
    for (int r = 0; r < rows.size(); ++r) {
        const auto row = range.first.row + r;
        const auto source = rows.at(r).index;
        if (source == row)
            continue;
        for (int column = range.first.column; column <= range.last.column; ++column) {
            const Address address{row, column};
            auto cell = sheet().cell({source, column});
            if (!cell.formula.isEmpty()) {
                cell.formula = shiftFormula(cell.formula, row - source, 0);
                cell.savedResult = {};
            }
            changes.append({address, sheet().cell(address), cell});
        }
    }
    pushChanges(label, std::move(changes));
}

void SpreadsheetEditor::changeAxis(bool rows, bool insert)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto range = m_view->selectedRange();
    if (!range.isValid())
        return;
    const auto axis = rows ? Sheet::Axis::Row : Sheet::Axis::Column;
    const int first = rows ? range.first.row : range.first.column;
    const int count = rows ? range.last.row - first + 1 : range.last.column - first + 1;
    auto next = m_book;
    switch (next.shiftSheet(next.active, axis, first, insert ? count : -count)) {
    case Sheet::ShiftResult::Changed:
        pushWorkbook(insert ? rows ? uiText(u"插入行") : uiText(u"插入列") : rows ? uiText(u"删除行") : uiText(u"删除列"), std::move(next));
        break;
    case Sheet::ShiftResult::WouldOverflow:
        emit notice(uiText(u"插入会把已有数据或格式移出工作表。"));
        break;
    case Sheet::ShiftResult::InvalidRange:
        emit notice(uiText(u"请选择工作表中的部分行或列。"));
        break;
    case Sheet::ShiftResult::ReadOnly:
        break;
    }
}

void SpreadsheetEditor::hideAxis(bool rows, bool hidden)
{
    finishEditing();
    const auto range = m_view->selectedRange();
    if (m_book.protectedDocument || !range.isValid())
        return;
    const auto axis = rows ? Sheet::Axis::Row : Sheet::Axis::Column;
    const auto [first, last] = visibilitySpan(rows, range, hidden);
    if (hidden && qint64(last) - first + 1 > EditLimit) {
        emit notice(uiText(u"请选择需要隐藏的部分行或列。"));
        return;
    }
    auto next = m_book;
    const auto result = next.sheets[next.active].setHidden(axis, first, last, hidden);
    if (result == Sheet::VisibilityResult::WouldHideAll)
        emit notice(uiText(u"工作表需要保留至少一行和一列可见。"));
    if (result == Sheet::VisibilityResult::Changed)
        pushWorkbook(hidden ? uiText(u"隐藏行列") : uiText(u"取消隐藏行列"), std::move(next));
}

void SpreadsheetEditor::addSheet()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto next = m_book;
    if (next.addSheet() >= 0)
        pushWorkbook(uiText(u"新增工作表"), std::move(next));
}

void SpreadsheetEditor::renameSheet()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto old = sheet().name;
    bool accepted = false;
    const auto name = QInputDialog::getText(this, uiText(u"重命名工作表"), uiText(u"工作表名称"),
                                           QLineEdit::Normal, old, &accepted).trimmed();
    if (!accepted || old == name)
        return;
    const auto error = m_book.validateSheetName(name, m_book.active);
    if (!error.isEmpty()) {
        emit notice(error);
        return;
    }
    auto next = m_book;
    if (!next.renameSheet(next.active, name))
        return;
    capturePosition();
    m_positions.insert(name, m_positions.value(old));
    pushWorkbook(uiText(u"重命名工作表"), std::move(next));
}

void SpreadsheetEditor::deleteSheet()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto next = m_book;
    if (next.deleteSheet(next.active))
        pushWorkbook(uiText(u"删除工作表"), std::move(next));
    else
        emit notice(uiText(u"工作簿需要保留至少一张可见工作表。"));
}

void SpreadsheetEditor::moveSheet(int direction)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto next = m_book;
    if (!direction)
        return;
    int target = next.active + direction;
    while (target >= 0 && target < next.sheets.size() && next.sheets.at(target).visibility != Sheet::Visible)
        target += direction;
    if (next.moveSheet(next.active, target))
        pushWorkbook(uiText(u"移动工作表"), std::move(next));
}

void SpreadsheetEditor::hideSheet()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto next = m_book;
    if (next.setSheetVisibility(next.active, Sheet::Hidden))
        pushWorkbook(uiText(u"隐藏工作表"), std::move(next));
    else
        emit notice(uiText(u"工作簿需要保留至少一张可见工作表。"));
}

void SpreadsheetEditor::unhideSheet()
{
    if (m_book.protectedDocument)
        return;
    QStringList names;
    for (const auto &sheet : m_book.sheets) {
        if (sheet.visibility == Sheet::Hidden)
            names.append(sheet.name);
    }
    if (names.isEmpty()) {
        emit notice(uiText(u"没有可恢复的隐藏工作表。"));
        return;
    }
    bool ok = false;
    const auto name = QInputDialog::getItem(this, uiText(u"取消隐藏工作表"), uiText(u"工作表"), names, 0, false, &ok);
    if (!ok)
        return;
    finishEditing();
    auto next = m_book;
    const int index = next.sheetIndex(name);
    if (next.setSheetVisibility(index, Sheet::Visible)) {
        next.setActiveSheet(index);
        pushWorkbook(uiText(u"取消隐藏工作表"), std::move(next));
    }
}

void SpreadsheetEditor::recalculate()
{
    finishEditing();
    m_results = calculate(m_book);
    updateFilteredRows();
    m_model->refresh();
    updateSelection();
    emit notice(uiText(u"工作簿已重算。"));
}

void SpreadsheetEditor::queueSize(bool rows, int index, int size)
{
    if (size <= 0)
        return;
    if (m_book.protectedDocument) {
        m_resizeTimer->start();
        return;
    }
    auto &pending = rows ? m_pendingRows : m_pendingColumns;
    const int maximum = rows ? 546 : 1790;
    pending.insert(index, qBound(1, qRound(size * 100.0 / sheet().zoom), maximum));
    m_resizeTimer->start();
    updateModifiedState();
}

void SpreadsheetEditor::flushSizes()
{
    m_resizeTimer->stop();
    if (m_book.protectedDocument) {
        m_view->applyGeometry(sheet(), m_filteredRows);
        return;
    }
    if (m_pendingRows.isEmpty() && m_pendingColumns.isEmpty())
        return;
    auto next = m_book;
    auto &target = next.sheets[next.active];
    target.rowHeights.insert(std::exchange(m_pendingRows, {}));
    target.columnWidths.insert(std::exchange(m_pendingColumns, {}));
    pushWorkbook(uiText(u"设置行高或列宽"), std::move(next));
}

void SpreadsheetEditor::goTo(const QString &reference)
{
    finishEditing();
    auto range = Range::parse(reference.trimmed());
    if (!range.isValid()) {
        const auto target = resolvedFormulaRange(m_book, m_book.active, reference);
        if (!target || !m_book.isSheetVisible(target->sheet)) {
            emit notice(uiText(u"请输入有效的单元格地址或指向可见工作表区域的名称。"));
            updateSelection();
            return;
        }
        switchSheet(target->sheet);
        range = target->range;
    }
    m_view->selectRange(range);
    focusGrid();
    updateSelection();
}

void SpreadsheetEditor::focusGrid()
{
    m_view->focusCurrentCell();
}

void SpreadsheetEditor::findReplace(bool replace)
{
    finishEditing();
    const bool editable = replace && !m_book.protectedDocument;
    QDialog dialog(this);
    dialog.setWindowTitle(editable ? uiText(u"查找和替换") : uiText(u"查找"));
    auto *layout = new QFormLayout(&dialog);
    auto *query = new QLineEdit(&dialog);
    auto *replacement = new QLineEdit(&dialog);
    auto *scope = new QComboBox(&dialog);
    scope->addItems({uiText(u"当前工作表"), uiText(u"整个工作簿")});
    auto *source = new QComboBox(&dialog);
    source->addItems({uiText(u"输入内容和公式"), uiText(u"显示值"), uiText(u"注释")});
    auto *caseSensitive = new QCheckBox(uiText(u"区分大小写"), &dialog);
    auto *whole = new QCheckBox(uiText(u"匹配整个单元格"), &dialog);
    auto *status = new QLabel(&dialog);
    layout->addRow(uiText(u"查找内容"), query);
    if (editable)
        layout->addRow(uiText(u"替换为"), replacement);
    layout->addRow(uiText(u"范围"), scope);
    layout->addRow(uiText(u"查找位置"), source);
    layout->addRow(caseSensitive);
    layout->addRow(whole);
    layout->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *find = buttons->addButton(uiText(u"查找下一处"), QDialogButtonBox::ActionRole);
    find->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto sensitivity = [caseSensitive] { return caseSensitive->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive; };
    const auto textAt = [this, source](int index, Address address, const Cell &cell) {
        if (source->currentIndex() == 2) {
            QStringList notes;
            if (!cell.note.isEmpty() && (cell.comments.isEmpty() || !cell.noteAuthor.startsWith(u"tc=")))
                notes.append(cell.note);
            for (const auto &message : cell.comments)
                notes.append(message.text);
            return notes.join(u'\n');
        }
        if (source->currentIndex() == 1)
            return displayValue(calculatedValue(cell, m_results, index, address), m_book.style(cell.style), m_book.date1904);
        return cellInputText(m_book, cell);
    };
    const auto matches = [&](int index, Address address, const Cell &cell) {
        const auto needle = query->text();
        if (needle.isEmpty())
            return false;
        const auto text = textAt(index, address, cell);
        return whole->isChecked() ? text.compare(needle, sensitivity()) == 0 : text.contains(needle, sensitivity());
    };
    struct Match { int sheet = -1; Address address; };
    const auto nextMatch = [&]() -> Match {
        const auto current = m_view->currentAddress();
        const int currentSheet = m_book.active;
        const auto findIn = [&](int index, bool afterCurrent, bool beforeCurrent) -> Match {
            const auto &cells = m_book.sheets.at(index).cells();
            const auto end = beforeCurrent && current.isValid() ? cells.upperBound(current.key()) : cells.cend();
            auto it = afterCurrent && current.isValid() ? cells.upperBound(current.key()) : cells.cbegin();
            for (; it != end; ++it) {
                const auto address = Address::fromKey(it.key());
                if (matches(index, address, it.value()))
                    return {index, address};
            }
            return {};
        };
        auto hit = findIn(currentSheet, true, false);
        if (hit.sheet >= 0)
            return hit;
        if (scope->currentIndex() == 1) {
            for (int step = 1; step < m_book.sheets.size(); ++step) {
                const int index = (currentSheet + step) % m_book.sheets.size();
                if (!m_book.isSheetVisible(index))
                    continue;
                hit = findIn(index, false, false);
                if (hit.sheet >= 0)
                    return hit;
            }
        }
        return findIn(currentSheet, false, true);
    };
    const auto reveal = [&](Match hit) {
        if (hit.sheet < 0) {
            status->setText(uiText(u"没有匹配项。"));
            return;
        }
        switchSheet(hit.sheet);
        m_view->selectRange({hit.address, hit.address});
        status->setText(uiText(u"找到 %1!%2").arg(sheet().name, hit.address.name()));
    };
    connect(find, &QPushButton::clicked, &dialog, [&] { reveal(nextMatch()); });
    if (editable) {
        const auto changed = [&](Workbook &book, int index, Address address, Cell cell) {
            auto text = textAt(index, address, cell);
            text.replace(query->text(), replacement->text(), sensitivity());
            if (source->currentIndex() == 2) {
                cell.note.replace(query->text(), replacement->text(), sensitivity());
                cell.note = cell.note.left(MaxCellText);
                if (cell.note.isEmpty())
                    cell.noteAuthor.clear();
                for (auto &message : cell.comments) {
                    if (message.text.contains(query->text(), sensitivity())) {
                        message.text.replace(query->text(), replacement->text(), sensitivity());
                        message.text = message.text.left(MaxCellText);
                        message.mentions.clear();
                    }
                }
            } else if (cell.formula.isEmpty() && cell.value.type == Value::Text) {
                cell.value = Value::string(text.left(MaxCellText));
            } else {
                cell = inputCell(book, cell, text);
            }
            return cell;
        };
        auto *replaceOne = buttons->addButton(uiText(u"替换当前项"), QDialogButtonBox::ActionRole);
        auto *replaceAll = buttons->addButton(uiText(u"全部替换"), QDialogButtonBox::ActionRole);
        connect(source, &QComboBox::currentIndexChanged, &dialog, [=](int index) {
            replacement->setEnabled(index != 1);
            replaceOne->setEnabled(index != 1);
            replaceAll->setEnabled(index != 1);
        });
        connect(replaceOne, &QPushButton::clicked, &dialog, [&, this] {
            const int index = m_book.active;
            const auto address = m_view->currentAddress();
            const auto previous = sheet().cell(address);
            if (!matches(index, address, previous)) {
                reveal(nextMatch());
                return;
            }
            const auto after = changed(m_book, index, address, previous);
            pushChanges(uiText(u"替换单元格"), {{address, previous, after}});
            status->setText(uiText(u"已替换 %1。").arg(address.name()));
        });
        connect(replaceAll, &QPushButton::clicked, &dialog, [&, this] {
            if (query->text().isEmpty())
                return;
            auto next = m_book;
            int count = 0;
            for (int index = 0; index < m_book.sheets.size(); ++index) {
                if (index != m_book.active && (scope->currentIndex() == 0 || !m_book.isSheetVisible(index)))
                    continue;
                const auto &cells = m_book.sheets.at(index).cells();
                for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
                    const auto address = Address::fromKey(it.key());
                    if (!matches(index, address, it.value()))
                        continue;
                    auto cell = changed(next, index, address, it.value());
                    if (cell != it.value()) {
                        next.sheets[index].setCell(address, std::move(cell));
                        ++count;
                    }
                }
            }
            if (count)
                pushWorkbook(uiText(u"全部替换"), std::move(next));
            status->setText(uiText(u"已替换 %1 个单元格。").arg(count));
        });
    }
    layout->addRow(buttons);
    query->setFocus();
    dialog.exec();
}

bool SpreadsheetEditor::hasClipboardRange() const
{
    const auto *data = QApplication::clipboard()->mimeData();
    return data && !m_clipboard.token.isEmpty() && data->data(ClipboardFormat) == m_clipboard.token;
}

}
