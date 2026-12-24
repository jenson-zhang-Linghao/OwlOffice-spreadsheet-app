#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetView.h"
#include "model/HomeFormats.h"
#include "ui/ribbon/RibbonWidgets.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QTabBar>
#include <QTimer>
#include <algorithm>
#include <numeric>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

void styleContextMenu(QMenu &menu, const QString &name)
{
    menu.setObjectName(name);
    menu.setStyle(ribbon::popupStyle());
    menu.setMinimumWidth(228);
    menu.setStyleSheet(uR"(
        QMenu {
            background: #ffffff; color: #25374b;
            border: 1px solid #cfd8e2; border-radius: 6px;
            padding: 4px; font-size: 13px;
        }
        QMenu::item {
            min-height: 22px; margin: 0 1px; padding: 3px 28px 3px 26px;
            border-radius: 4px; background: transparent;
        }
        QMenu::item:selected { background: #e5f1fb; color: #194873; }
        QMenu::item:disabled { color: #9ba6b4; }
        QMenu::separator { height: 1px; background: #e2e8ef; margin: 4px 8px; }
        QMenu::icon { left: 7px; }
    )"_s);
}

void command(QMenu &menu, QStringView title, QStringView artwork, bool enabled,
             const auto &apply, const QKeySequence &shortcut = {})
{
    auto label = title.toString();
    if (!shortcut.isEmpty())
        label += u'\t' + shortcut.toString(QKeySequence::NativeText);
    // Keep the shortcut label without registering a second application shortcut.
    auto *action = menu.addAction(ribbon::icon(artwork), label, &menu, apply);
    action->setEnabled(enabled);
}

QMenu &submenu(QMenu &menu, QStringView title, QStringView artwork, bool enabled)
{
    auto *result = menu.addMenu(ribbon::icon(artwork), title.toString());
    result->setEnabled(enabled);
    return *result;
}

}

void SpreadsheetEditor::prepareContextMenu()
{
    finishEditing();
    if (m_borderTool != BorderTool::None || !m_paintStyles.isEmpty()) {
        m_paintStyles.clear();
        setBorderTool(BorderTool::None);
    }
}

void SpreadsheetEditor::addClipboardMenuActions(QMenu &menu, bool canCopy, bool canPaste)
{
    const auto *clipboard = QApplication::clipboard()->mimeData();
    const bool writable = !m_book.protectedDocument;
    const bool pasteEnabled = writable && canPaste && clipboard && clipboard->hasText();
    const bool internal = pasteEnabled && hasClipboardRange();
    command(menu, uiTextView(u"剪切"), u"cut", writable && canCopy, [this] { copy(true); }, QKeySequence::Cut);
    command(menu, uiTextView(u"复制"), u"copy", canCopy, [this] { copy(); }, QKeySequence::Copy);
    command(menu, uiTextView(u"仅复制可见单元格"), u"copy", selection().isValid(), [this] { copyVisibleCells(); });
    command(menu, uiTextView(u"粘贴"), u"paste", pasteEnabled, [this] { paste(); }, QKeySequence::Paste);
    auto &special = submenu(menu, uiTextView(u"选择性粘贴"), u"paste", pasteEnabled);
    command(special, uiTextView(u"粘贴值"), {}, pasteEnabled, [this] { pasteSpecial(PasteMode::Values); });
    command(special, uiTextView(u"粘贴公式"), u"sigma", internal, [this] { pasteSpecial(PasteMode::Formulas); });
    command(special, uiTextView(u"粘贴格式"), u"formatPainter", internal, [this] { pasteSpecial(PasteMode::Format); });
    command(special, uiTextView(u"转置粘贴"), {}, pasteEnabled, [this] { pasteSpecial(PasteMode::Transpose); });
    command(special, uiTextView(u"纯文本"), {}, pasteEnabled, [this] { pasteSpecial(PasteMode::Text); });
}

void SpreadsheetEditor::showGridMenu(const QPoint &position)
{
    const bool writable = !m_book.protectedDocument;
    if (hasSelectedChart()) {
        QMenu menu(this);
        styleContextMenu(menu, u"chartContextMenu"_s);
        command(menu, uiTextView(u"编辑图表"), u"cellFormat", writable, [this] { editChart(); }, QKeySequence(Qt::Key_F2));
        command(menu, uiTextView(u"删除图表"), u"deleteCells", writable, [this] { deleteChart(); }, QKeySequence(Qt::Key_Delete));
        menu.exec(position);
        return;
    }
    const auto area = selection();
    const auto ranges = m_view->selectedRanges();
    const auto count = std::accumulate(ranges.cbegin(), ranges.cend(), qint64(0),
                                      [](qint64 total, Range range) { return total + range.size(); });
    const bool canFormat = writable && count > 0 && count <= EditLimit;
    const auto active = sheet().anchor(m_view->currentAddress());
    const bool merged = area.isValid() && sheet().intersectsMerge(area);
    const bool canMerge = canFormat && area.size() > 1 && !merged;
    const bool changeRows = writable && area.isValid() && area.last.row - area.first.row + 1 < MaxRows;
    const bool changeColumns = writable && area.isValid() && area.last.column - area.first.column + 1 < MaxColumns;
    const auto filter = sheet().filter.range;
    const bool filteredColumn = filter.isValid() && filter.contains(active);
    const auto singleCellRegion = writable && !filter.isValid() && area.size() == 1
        ? currentRegion(sheet(), area.first) : Range{};
    const auto sorting = writable ? sortRange(singleCellRegion) : Range{};
    const bool canSort = sorting.isValid() && sorting.size() <= EditLimit && sorting.first.row < sorting.last.row
        && !sheet().intersectsMerge(sorting);
    const auto filterArea = writable && !filter.isValid() && area.isValid()
        ? (singleCellRegion.isValid() ? singleCellRegion : area) : Range{};
    const bool canStartFilter = filterArea.isValid() && filterArea.first.row < filterArea.last.row
        && !sheet().intersectsMerge(filterArea);

    QMenu menu(this);
    styleContextMenu(menu, u"cellContextMenu"_s);
    addClipboardMenuActions(menu, area.isValid() && area.size() <= EditLimit, area.isValid());
    menu.addSeparator();
    auto &insert = submenu(menu, uiTextView(u"插入"), u"insertCells", changeRows || changeColumns);
    command(insert, uiTextView(u"整行"), u"insertCells", changeRows, [this] { changeAxis(true, true); });
    command(insert, uiTextView(u"整列"), u"insertCells", changeColumns, [this] { changeAxis(false, true); });
    const bool append = area.isValid() && qint64(area.last.row) + 1 + (area.last.row - area.first.row + 1) <= MaxRows
        && changeRows;
    command(insert, uiTextView(u"在下方追加行"), u"appendRow", append, [this] { appendRows(); });
    auto &remove = submenu(menu, uiTextView(u"删除"), u"deleteCells", changeRows || changeColumns);
    command(remove, uiTextView(u"整行"), u"deleteCells", changeRows, [this] { changeAxis(true, false); });
    command(remove, uiTextView(u"整列"), u"deleteCells", changeColumns, [this] { changeAxis(false, false); });
    auto &clearMenu = submenu(menu, uiTextView(u"清除"), u"clear", writable && count > 0);
    command(clearMenu, uiTextView(u"清除内容"), u"clear", writable && count > 0,
            [this] { clearContents(); }, QKeySequence(Qt::Key_Delete));
    command(clearMenu, uiTextView(u"清除格式"), {}, writable && count > 0, [this] { clear(ClearMode::Formats); });
    command(clearMenu, uiTextView(u"清除批注和注释"), u"deleteComment", writable && count > 0, [this] { clear(ClearMode::Notes); });
    command(clearMenu, uiTextView(u"清除全部"), {}, writable && count > 0, [this] { clear(ClearMode::All); });
    menu.addSeparator();
    auto &sortingMenu = submenu(menu, uiTextView(u"排序"), u"sortFilter", canSort);
    command(sortingMenu, uiTextView(u"升序"), {}, canSort, [this] { sortSelection(false); });
    command(sortingMenu, uiTextView(u"降序"), {}, canSort, [this] { sortSelection(true); });
    auto &filterMenu = submenu(menu, uiTextView(u"筛选"), u"filter", writable && (filter.isValid() || canStartFilter));
    if (filter.isValid()) {
        command(filterMenu, uiTextView(u"打开该列筛选菜单…"), {}, writable && filteredColumn,
                [this, active] { filterColumn(active.column); });
        command(filterMenu, uiTextView(u"清除筛选条件"), {}, writable && sheet().filter.isActive(), [this] { clearFilter(); });
        command(filterMenu, uiTextView(u"关闭自动筛选"), {}, writable, [this] { removeFilter(); });
    } else {
        command(filterMenu, uiTextView(u"开启自动筛选…"), {}, canStartFilter, [this] { filterSelection(); });
    }
    command(menu, uiTextView(u"向下填充"), u"fillDown",
            canFormat && area.isValid() && !merged && (area.last.row > area.first.row || area.first.row > 0),
            [this] { fillDown(); }, QKeySequence(Qt::CTRL | Qt::Key_D));
    command(menu, uiTextView(u"向右填充"), u"fillDown",
            canFormat && area.isValid() && !merged && (area.last.column > area.first.column || area.first.column > 0),
            [this] { fillRight(); }, QKeySequence(Qt::CTRL | Qt::Key_R));
    command(menu, uiTextView(u"查找…"), u"find", true, [this] { findReplace(false); }, QKeySequence::Find);
    menu.addSeparator();
    command(menu, uiTextView(u"设置单元格格式…"), u"cellFormat", canFormat, [this] { formatCellsDialog(); });
    command(menu, uiTextView(u"编辑单元格"), {}, writable && active.isValid(),
            [this] { QTimer::singleShot(0, m_view, &SheetView::editCurrentCell); }, QKeySequence(Qt::Key_F2));
    const bool note = active.isValid() && !sheet().cell(active).note.isEmpty();
    command(menu, note ? uiTextView(u"编辑注释…") : uiTextView(u"新建注释…"), {}, writable && active.isValid(), [this] { editNote(); });
    command(menu, uiTextView(u"合并单元格"), u"merge", canMerge, [this] { mergeSelection(); });
    command(menu, uiTextView(u"取消合并单元格"), {}, writable && merged, [this] { unmergeSelection(); });
    menu.exec(position);
}

std::pair<int, int> SpreadsheetEditor::visibilitySpan(bool rows, Range area, bool hidden) const
{
    if (!area.isValid())
        return {-1, -1};
    int first = rows ? area.first.row : area.first.column;
    int last = rows ? area.last.row : area.last.column;
    const auto &indexes = rows ? sheet().hiddenRows : sheet().hiddenColumns;
    const int limit = rows ? MaxRows : MaxColumns;
    // A visible header just after a manually hidden block can restore that block.
    if (!hidden && first == last && !indexes.contains(first)) {
        while (first > 0 && indexes.contains(first - 1))
            --first;
        if (first == last) {
            int next = last + 1;
            while (next < limit && indexes.contains(next))
                ++next;
            if (next == limit)
                last = next - 1;
        }
    }
    return {first, last};
}

void SpreadsheetEditor::showHeaderMenu(Qt::Orientation orientation, const QPoint &position)
{
    const bool rows = orientation == Qt::Vertical;
    const bool writable = !m_book.protectedDocument;
    const auto area = selection();
    const int limit = rows ? MaxRows : MaxColumns;
    const int count = rows ? area.last.row - area.first.row + 1 : area.last.column - area.first.column + 1;
    const bool structure = writable && area.isValid() && count < limit;
    const bool canResize = writable && area.isValid() && count <= EditLimit;
    const auto [first, last] = visibilitySpan(rows, area, false);
    const auto &indexes = rows ? sheet().hiddenRows : sheet().hiddenColumns;
    const bool canUnhide = writable && area.isValid()
        && std::any_of(indexes.cbegin(), indexes.cend(), [=](int index) { return index >= first && index <= last; });
    const auto [hideFirst, hideLast] = visibilitySpan(rows, area, true);
    const auto alreadyHidden = std::count_if(indexes.cbegin(), indexes.cend(), [=](int index) {
        return index >= hideFirst && index <= hideLast;
    });
    const auto newlyHidden = count - alreadyHidden;
    const bool canHide = structure && count <= EditLimit && newlyHidden > 0 && indexes.size() + newlyHidden < limit;
    const auto ranges = m_view->selectedRanges();
    const auto cells = std::accumulate(ranges.cbegin(), ranges.cend(), qint64(0),
                                       [](qint64 total, Range range) { return total + range.size(); });

    QMenu menu(this);
    styleContextMenu(menu, rows ? u"rowContextMenu"_s : u"columnContextMenu"_s);
    addClipboardMenuActions(menu, area.isValid() && area.size() <= EditLimit, area.isValid());
    menu.addSeparator();
    command(menu, rows ? uiTextView(u"插入行") : uiTextView(u"插入列"), u"insertCells", structure, [this, rows] { changeAxis(rows, true); });
    command(menu, rows ? uiTextView(u"删除行") : uiTextView(u"删除列"), u"deleteCells", structure, [this, rows] { changeAxis(rows, false); });
    command(menu, uiTextView(u"清除内容"), u"clear", writable && cells > 0, [this] { clearContents(); }, QKeySequence(Qt::Key_Delete));
    menu.addSeparator();
    command(menu, rows ? uiTextView(u"行高…") : uiTextView(u"列宽…"), u"cellFormat", canResize, [this, rows] { dimensionSize(rows, false); });
    command(menu, rows ? uiTextView(u"自动调整行高") : uiTextView(u"自动调整列宽"), {}, canResize, [this, rows] { dimensionSize(rows, true); });
    command(menu, rows ? uiTextView(u"隐藏行") : uiTextView(u"隐藏列"), {}, canHide, [this, rows] { hideAxis(rows, true); });
    command(menu, rows ? uiTextView(u"取消隐藏行") : uiTextView(u"取消隐藏列"), {}, canUnhide, [this, rows] { hideAxis(rows, false); });
    command(menu, uiTextView(u"设置单元格格式…"), u"cellFormat", writable && cells > 0 && cells <= EditLimit,
            [this] { formatCellsDialog(); });
    menu.exec(position);
}

bool SpreadsheetEditor::eventFilter(QObject *object, QEvent *event)
{
    if (object != m_tabs)
        return QWidget::eventFilter(object, event);
    if (event->type() == QEvent::ContextMenu) {
        auto *context = static_cast<QContextMenuEvent *>(event);
        const auto point = context->reason() == QContextMenuEvent::Keyboard
            ? m_tabs->tabRect(m_tabs->currentIndex()).center() : context->pos();
        event->accept();
        showSheetMenu(point);
        return true;
    }
    if (event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Menu || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier)) {
            showSheetMenu(m_tabs->tabRect(m_tabs->currentIndex()).center());
            return true;
        }
        if (key->key() == Qt::Key_F2 && key->modifiers() == Qt::NoModifier) {
            renameSheet();
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
}

void SpreadsheetEditor::showSheetMenu(const QPoint &position)
{
    const auto tab = m_tabs->tabAt(position);
    if (tab < 0)
        return;
    prepareContextMenu();
    activateTab(tab);
    const bool writable = !m_book.protectedDocument;
    const bool otherVisible = m_tabs->count() > 1;
    const bool hidden = std::any_of(m_book.sheets.cbegin(), m_book.sheets.cend(),
                                    [](const Sheet &item) { return item.visibility == Sheet::Hidden; });
    QMenu menu(this);
    styleContextMenu(menu, u"sheetTabContextMenu"_s);
    menu.addAction(sheet().name)->setEnabled(false);
    command(menu, uiTextView(u"新增工作表"), u"fileNew", writable, [this] { addSheet(); });
    command(menu, uiTextView(u"重命名…"), {}, writable, [this] { renameSheet(); }, QKeySequence(Qt::Key_F2));
    menu.addSeparator();
    command(menu, uiTextView(u"向左移动"), u"indentLess", writable && tab > 0, [this] { moveSheet(-1); });
    command(menu, uiTextView(u"向右移动"), u"indentMore", writable && tab < m_tabs->count() - 1, [this] { moveSheet(1); });
    command(menu, uiTextView(u"隐藏工作表"), {}, writable && otherVisible, [this] { hideSheet(); });
    command(menu, uiTextView(u"取消隐藏工作表…"), {}, writable && hidden, [this] { unhideSheet(); });
    menu.addSeparator();
    command(menu, uiTextView(u"删除工作表"), u"deleteCells", writable && otherVisible, [this] { deleteSheet(); });
    menu.exec(m_tabs->mapToGlobal(position));
}

}
