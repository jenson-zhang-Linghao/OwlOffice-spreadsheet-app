#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetModel.h"
#include "editor/SheetView.h"

#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

qint64 sectionExtent(int first, int last, int base, const QMap<int, int> &sizes,
                     const QSet<int> &hidden, int zoom, int minimum)
{
    if (first > last)
        return 0;
    const auto scaled = [zoom, minimum](int size) { return qMax(minimum, qRound(size * zoom / 100.0)); };
    const int step = scaled(base);
    qint64 total = qint64(last - first + 1) * step;
    for (auto it = sizes.lowerBound(first); it != sizes.cend() && it.key() <= last; ++it)
        total += scaled(it.value()) - step;
    for (const int index : hidden) {
        if (first <= index && index <= last)
            total -= scaled(sizes.value(index, base));
    }
    return total;
}

}

void SpreadsheetEditor::setGridLines(bool show)
{
    if (m_book.protectedDocument || sheet().gridLines == show)
        return;
    finishEditing();
    auto next = m_book;
    next.sheets[next.active].gridLines = show;
    pushWorkbook(uiText(u"切换网格线"), std::move(next));
}

void SpreadsheetEditor::setHeadings(bool show)
{
    if (m_book.protectedDocument || sheet().headings == show)
        return;
    finishEditing();
    auto next = m_book;
    next.sheets[next.active].headings = show;
    pushWorkbook(uiText(u"切换行列标题"), std::move(next));
}

bool SpreadsheetEditor::formulaBarVisible() const
{
    return !m_formulaStrip->isHidden();
}

void SpreadsheetEditor::setFormulaBarVisible(bool show)
{
    if (show == formulaBarVisible())
        return;
    if (!show)
        finishEditing();
    m_formulaStrip->setVisible(show);
    focusGrid();
    emit selectionUpdated();
}

bool SpreadsheetEditor::showsFormulas() const
{
    return sheet().showFormulas;
}

void SpreadsheetEditor::showFormulas(bool show)
{
    if (sheet().showFormulas == show)
        return;
    finishEditing();
    if (m_book.protectedDocument) {
        m_book.sheets[m_book.active].showFormulas = show;
        m_model->refresh();
        emit selectionUpdated();
        return;
    }
    auto next = m_book;
    next.sheets[next.active].showFormulas = show;
    pushWorkbook(uiText(u"切换公式显示"), std::move(next));
}

void SpreadsheetEditor::toggleFreeze()
{
    if (sheet().freeze != Address{0, 0}) {
        setFrozenPanes({0, 0});
    } else if (const auto at = m_view->currentAddress(); at.isValid() && at != Address{0, 0}) {
        setFrozenPanes(at);
    } else if (!m_book.protectedDocument) {
        emit notice(uiText(u"选择冻结区域右下方的第一个单元格。"));
    }
}

void SpreadsheetEditor::setFrozenPanes(Address split)
{
    if (m_book.protectedDocument || !split.isValid() || split == sheet().freeze)
        return;
    finishEditing();
    auto next = m_book;
    next.sheets[next.active].freeze = split;
    pushWorkbook(split == Address{0, 0} ? uiText(u"取消冻结窗格") : uiText(u"冻结窗格"), std::move(next));
    focusGrid();
}

void SpreadsheetEditor::syncZoomControls()
{
    const QSignalBlocker blocker(m_zoom);
    m_zoom->setValue(sheet().zoom);
    m_zoomText->setText(u"%1%"_s.arg(sheet().zoom));
}

void SpreadsheetEditor::setZoom(int percent)
{
    const int zoom = qBound(MinSheetZoom, percent, MaxSheetZoom);
    if (zoom == sheet().zoom)
        return;
    finishEditing();
    m_book.sheets[m_book.active].zoom = zoom;
    m_view->applyZoom(sheet(), m_filteredRows);
    syncZoomControls();
    emit selectionUpdated();
}

void SpreadsheetEditor::zoomToSelection()
{
    finishEditing();
    auto range = selection();
    if (!range.isValid())
        return;
    for (const auto &part : m_view->selectedRanges()) {
        range.first = {qMin(range.first.row, part.first.row), qMin(range.first.column, part.first.column)};
        range.last = {qMax(range.last.row, part.last.row), qMax(range.last.column, part.last.column)};
    }
    const auto &target = sheet();
    const auto hiddenRows = target.hiddenRows | m_filteredRows;
    const auto size = m_view->viewport()->size() - QSize(12, 12);
    const auto minColumn = m_view->horizontalHeader()->minimumSectionSize();
    const auto minRow = m_view->verticalHeader()->minimumSectionSize();
    const auto extent = [&](int zoom, bool includeFrozen) {
        const int column = includeFrozen && target.freeze.column ? qMax(range.first.column, target.freeze.column) : range.first.column;
        const int row = includeFrozen && target.freeze.row ? qMax(range.first.row, target.freeze.row) : range.first.row;
        const int columns = includeFrozen ? qMin(range.last.column + 1, target.freeze.column) : 0;
        const int rows = includeFrozen ? qMin(range.last.row + 1, target.freeze.row) : 0;
        return std::pair{
            sectionExtent(0, columns - 1, target.defaultColumnWidth, target.columnWidths, target.hiddenColumns, zoom, minColumn)
                + sectionExtent(column, range.last.column, target.defaultColumnWidth, target.columnWidths, target.hiddenColumns, zoom, minColumn),
            sectionExtent(0, rows - 1, target.defaultRowHeight, target.rowHeights, hiddenRows, zoom, minRow)
                + sectionExtent(row, range.last.row, target.defaultRowHeight, target.rowHeights, hiddenRows, zoom, minRow)};
    };
    const auto [width, height] = extent(MinSheetZoom, false);
    if (!width || !height)
        return;
    int low = MinSheetZoom;
    int high = MaxSheetZoom;
    while (low < high) {
        const int middle = (low + high + 1) / 2;
        const auto [w, h] = extent(middle, true);
        if (w <= size.width() && h <= size.height())
            low = middle;
        else
            high = middle - 1;
    }
    setZoom(low);
    m_view->scrollToRangeStart(range);
}

void SpreadsheetEditor::zoomDialog()
{
    finishEditing();
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"缩放"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *choices = new QGroupBox(uiText(u"缩放比例"), &dialog);
    auto *options = new QGridLayout(choices);
    auto *modes = new QButtonGroup(choices);
    const int current = sheet().zoom;
    int index = 0;
    for (const auto percent : {200, 100, 75, 50, 25}) {
        auto *preset = new QRadioButton(u"%1%"_s.arg(percent), choices);
        modes->addButton(preset, percent);
        options->addWidget(preset, index / 3, index % 3);
        preset->setChecked(current == percent);
        ++index;
    }
    constexpr int Fit = 1;
    constexpr int Custom = 2;
    auto *fit = new QRadioButton(uiText(u"缩放到选区"), choices);
    modes->addButton(fit, Fit);
    options->addWidget(fit, 2, 0, 1, 3);
    auto *custom = new QRadioButton(uiText(u"自定义"), choices);
    modes->addButton(custom, Custom);
    options->addWidget(custom, 3, 0);
    auto *value = new QSpinBox(choices);
    value->setObjectName(u"viewZoomPercent"_s);
    value->setAccessibleName(uiText(u"自定义缩放比例"));
    value->setRange(MinSheetZoom, MaxSheetZoom);
    value->setSuffix(u"%"_s);
    value->setValue(current);
    options->addWidget(value, 3, 1, 1, 2);
    if (!modes->checkedButton())
        custom->setChecked(true);
    value->setEnabled(custom->isChecked());
    connect(custom, &QRadioButton::toggled, value, &QSpinBox::setEnabled);
    layout->addWidget(choices);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const int mode = modes->checkedId();
    if (mode == Fit)
        zoomToSelection();
    else
        setZoom(mode == Custom ? value->value() : mode);
}

}
