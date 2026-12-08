#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetView.h"
#include "formula/References.h"
#include "model/HomeFormats.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDataStream>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QIODevice>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

Range dataArea(const Sheet &sheet, Range range)
{
    if (range.size() != 1)
        return range;
    if (sheet.filter.range.contains(range.first))
        return sheet.filter.range;
    const auto table = std::ranges::find_if(sheet.tables, [range](const StyledTable &item) { return item.range.contains(range.first); });
    return table != sheet.tables.end() ? table->range : currentRegion(sheet, range.first);
}

QString columnLabel(const Sheet &sheet, int row, int column, bool header)
{
    const auto letter = columnName(column);
    const auto title = header ? sheet.cell({row, column}).value.display().trimmed() : QString{};
    return title.isEmpty() ? letter : u"%1　%2"_s.arg(letter, title);
}

bool hasDataHeader(const Sheet &sheet, Range range)
{
    for (const auto &table : sheet.tables) {
        if (table.range == range)
            return table.header;
    }
    if (sheet.filter.range == range)
        return true;
    for (int column = range.first.column; column <= range.last.column; ++column) {
        const auto cell = sheet.cell({range.first.row, column});
        if (!cell.formula.isEmpty() || cell.value.type != Value::Text || cell.value.text.trimmed().isEmpty())
            return false;
    }
    return true;
}

}

void SpreadsheetEditor::sortDialog()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto range = dataArea(sheet(), selection());
    if (!range.isValid() || range.size() > EditLimit || range.first.row >= range.last.row || m_view->selectedRanges().size() != 1) {
        emit notice(uiText(u"请选择至少两行的连续数据区域。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"自定义排序"));
    auto *layout = new QFormLayout(&dialog);
    layout->addRow(uiText(u"排序区域"), new QLabel(range.name(), &dialog));
    auto *headers = new QCheckBox(uiText(u"首行为标题"), &dialog);
    headers->setObjectName(u"sortHeaders"_s);
    headers->setChecked(hasDataHeader(sheet(), range));
    layout->addRow(headers);
    auto *primary = new QComboBox(&dialog);
    auto *secondary = new QComboBox(&dialog);
    primary->setObjectName(u"sortPrimaryColumn"_s);
    secondary->setObjectName(u"sortSecondaryColumn"_s);
    auto *firstOrder = new QComboBox(&dialog);
    auto *secondOrder = new QComboBox(&dialog);
    firstOrder->addItems({uiText(u"升序"), uiText(u"降序")});
    secondOrder->addItems({uiText(u"升序"), uiText(u"降序")});
    auto *first = new QHBoxLayout;
    first->addWidget(primary, 1);
    first->addWidget(firstOrder);
    layout->addRow(uiText(u"主要关键字"), first);
    auto *second = new QHBoxLayout;
    second->addWidget(secondary, 1);
    second->addWidget(secondOrder);
    layout->addRow(uiText(u"次要关键字"), second);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    const auto refresh = [&] {
        const int selected = primary->count() ? primary->currentData().toInt() : m_view->currentAddress().column;
        const int extra = secondary->count() ? secondary->currentData().toInt() : -1;
        primary->clear();
        secondary->clear();
        secondary->addItem(uiText(u"无"), -1);
        for (int column = range.first.column; column <= range.last.column; ++column) {
            const auto label = columnLabel(sheet(), range.first.row, column, headers->isChecked());
            primary->addItem(label, column);
            secondary->addItem(label, column);
        }
        primary->setCurrentIndex(qMax(0, primary->findData(selected)));
        secondary->setCurrentIndex(qMax(0, secondary->findData(extra)));
    };
    connect(headers, &QCheckBox::toggled, &dialog, refresh);
    connect(secondary, &QComboBox::currentIndexChanged, &dialog, [=] {
        secondOrder->setEnabled(secondary->currentData().toInt() >= 0);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return;
    range.first.row += int(headers->isChecked());
    const int column = primary->currentData().toInt();
    const int extra = secondary->currentData().toInt();
    QList<std::pair<int, bool>> keys{{column, firstOrder->currentIndex() == 1}};
    if (extra >= 0 && extra != column)
        keys.append({extra, secondOrder->currentIndex() == 1});
    sortRows(range, keys, uiText(u"自定义排序"));
}

void SpreadsheetEditor::removeDuplicates()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto range = dataArea(sheet(), selection());
    if (!range.isValid() || range.size() > EditLimit || range.first.row >= range.last.row
        || sheet().intersectsMerge(range) || m_view->selectedRanges().size() != 1) {
        emit notice(uiText(u"请选择至少两行且没有合并单元格的连续数据区域。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"删除重复项"));
    auto *layout = new QFormLayout(&dialog);
    layout->addRow(uiText(u"数据区域"), new QLabel(range.name(), &dialog));
    auto *headers = new QCheckBox(uiText(u"首行为标题"), &dialog);
    headers->setObjectName(u"duplicateHeaders"_s);
    headers->setChecked(hasDataHeader(sheet(), range));
    layout->addRow(headers);
    auto *columns = new QListWidget(&dialog);
    columns->setObjectName(u"duplicateColumns"_s);
    columns->setAccessibleName(uiText(u"用于判断重复的列"));
    for (int column = range.first.column; column <= range.last.column; ++column) {
        auto *item = new QListWidgetItem(columnLabel(sheet(), range.first.row, column, headers->isChecked()), columns);
        item->setCheckState(Qt::Checked);
    }
    layout->addRow(uiText(u"比较列"), columns);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    const auto selectedColumns = [&] {
        QList<int> selected;
        for (int index = 0; index < columns->count(); ++index) {
            if (columns->item(index)->checkState() == Qt::Checked)
                selected.append(range.first.column + index);
        }
        return selected;
    };
    connect(columns, &QListWidget::itemChanged, &dialog, [&] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!selectedColumns().isEmpty());
    });
    connect(headers, &QCheckBox::toggled, &dialog, [&](bool checked) {
        for (int index = 0; index < columns->count(); ++index)
            columns->item(index)->setText(columnLabel(sheet(), range.first.row, range.first.column + index, checked));
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    range.first.row += int(headers->isChecked());
    const auto compare = selectedColumns();
    QSet<QByteArray> seen;
    QList<int> kept;
    for (int row = range.first.row; row <= range.last.row; ++row) {
        QByteArray key;
        QDataStream stream(&key, QIODevice::WriteOnly);
        for (const int column : compare) {
            const Address at{row, column};
            const auto value = calculatedValue(sheet().cell(at), m_results, m_book.active, at);
            stream << quint8(value.type);
            if (value.type == Value::Number || value.type == Value::Boolean)
                stream << (value.number == 0 ? 0.0 : value.number);
            else if (value.type == Value::Text || value.type == Value::Error)
                stream << value.text.toCaseFolded();
        }
        if (!seen.contains(key)) {
            seen.insert(std::move(key));
            kept.append(row);
        }
    }
    const int removed = range.last.row - range.first.row + 1 - int(kept.size());
    if (removed <= 0) {
        emit notice(uiText(u"未找到重复项。"));
        return;
    }
    QList<CellChange> changes;
    for (int row = range.first.row; row <= range.last.row; ++row) {
        const int from = kept.value(row - range.first.row, -1);
        if (from == row)
            continue;
        for (int column = range.first.column; column <= range.last.column; ++column) {
            const Address at{row, column};
            const auto before = sheet().cell(at);
            Cell after;
            if (from >= 0) {
                after = sheet().cell({from, column});
                if (!after.formula.isEmpty()) {
                    after.formula = shiftFormula(after.formula, row - from, 0);
                    after.savedResult = {};
                }
            } else {
                after.style = before.style;
            }
            changes.append({at, before, std::move(after)});
        }
    }
    pushChanges(uiText(u"删除重复项"), std::move(changes));
    emit notice(uiText(u"已删除 %1 行重复数据，保留 %2 行。").arg(removed).arg(kept.size()));
}

}
