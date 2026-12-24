#include "editor/SpreadsheetEditor.h"
#include "formula/References.h"
#include "ui/UiLanguage.h"
#include "editor/SheetView.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>

using namespace Qt::StringLiterals;

namespace hump {

void SpreadsheetEditor::defineName()
{
    if (finishEditing(true))
        editDefinedName(-1);
}

bool SpreadsheetEditor::editDefinedName(int index)
{
    if (m_book.protectedDocument)
        return false;
    const bool create = index < 0;
    const auto saved = create ? DefinedName{} : m_book.definedNames.at(index);
    auto *parent = QApplication::activeModalWidget();
    QDialog dialog(parent ? parent : this);
    dialog.setWindowTitle(uiText(create ? u"新建名称" : u"编辑名称"));
    dialog.setMinimumWidth(455);
    auto *layout = new QFormLayout(&dialog);
    auto *name = new QLineEdit(saved.name, &dialog);
    name->setObjectName(u"definedNameInput"_s);
    name->setMaxLength(255);
    auto *scope = new QComboBox(&dialog);
    scope->setObjectName(u"definedNameScope"_s);
    scope->addItem(uiText(u"工作簿"), QString{});
    for (const auto &sheet : m_book.sheets)
        scope->addItem(sheet.name, sheet.name);
    scope->setCurrentIndex(scope->findData(saved.scope));
    scope->setEnabled(create);
    auto *target = new QLineEdit(&dialog);
    target->setObjectName(u"definedNameTarget"_s);
    target->setText(u'=' + (create ? absoluteFormulaRange(sheet().name, m_view->selectedRange()) : saved.formula));
    target->setPlaceholderText(u"=Sheet1!$A$1:$A$5"_s);
    auto *comment = new QLineEdit(saved.comment, &dialog);
    comment->setMaxLength(255);
    auto *error = new QLabel(&dialog);
    error->setWordWrap(true);
    error->hide();
    layout->addRow(uiText(u"名称"), name);
    layout->addRow(uiText(u"作用域"), scope);
    layout->addRow(uiText(u"引用位置"), target);
    layout->addRow(uiText(u"说明"), comment);
    layout->addRow(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        auto entry = saved;
        entry.name = name->text().trimmed();
        entry.scope = scope->currentData().toString();
        entry.comment = comment->text();
        entry.formula = target->text().trimmed();
        if (entry.formula.startsWith(u'='))
            entry.formula = entry.formula.sliced(1).trimmed();
        auto message = m_book.validateDefinedName(entry, index);
        if (message.isEmpty() && (create || entry.formula != saved.formula)) {
            const auto expanded = expandWorkbookAreas(entry.formula);
            const auto reference = referenceAt(expanded, 0);
            if (reference && reference->start == 0 && reference->end == expanded.size()
                && reference->first.workbook.isEmpty()
                && (!reference->last || reference->last->workbook.isEmpty())) {
                const int context = entry.scope.isEmpty() ? m_book.active : m_book.sheetIndex(entry.scope);
                if (const auto range = resolvedFormulaRange(m_book, context, entry.formula))
                    entry.formula = absoluteFormulaRange(m_book.sheets.at(range->sheet).name, range->range);
                else
                    message = uiText(u"引用区域必须位于同一张有效的工作表。");
            } else if (!canParseFormula(entry.formula)) {
                message = uiText(u"公式无效或包含暂不支持的语法。");
            }
        }
        if (message.isEmpty() && entry == saved) {
            dialog.reject();
            return;
        }
        if (message.isEmpty()) {
            auto next = m_book;
            if (next.setDefinedName(index, std::move(entry))) {
                pushWorkbook(uiText(create ? u"新建名称" : u"编辑名称"), std::move(next));
                dialog.accept();
                return;
            }
            message = uiText(u"新名称与公式所在工作表的局部名称冲突。");
        }
        error->setText(message);
        error->show();
    });
    name->setFocus();
    name->selectAll();
    return dialog.exec() == QDialog::Accepted;
}

void SpreadsheetEditor::manageNames()
{
    if (!finishEditing(true))
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"名称管理器"));
    dialog.resize(710, 365);
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(&dialog);
    table->setObjectName(u"definedNamesTable"_s);
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels({uiText(u"名称"), uiText(u"作用域"), uiText(u"引用位置"), uiText(u"说明")});
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(table);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *create = buttons->addButton(uiText(u"新建名称"), QDialogButtonBox::ActionRole);
    auto *edit = buttons->addButton(uiText(u"编辑名称"), QDialogButtonBox::ActionRole);
    auto *remove = buttons->addButton(uiText(u"删除名称"), QDialogButtonBox::ActionRole);
    auto *jump = buttons->addButton(uiText(u"定位"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto selected = [&] {
        const auto *item = table->item(table->currentRow(), 0);
        return item ? item->data(Qt::UserRole).toInt() : -1;
    };
    std::optional<SheetReference> location;
    const auto update = [&] {
        const int index = selected();
        create->setEnabled(!m_book.protectedDocument);
        edit->setEnabled(index >= 0 && !m_book.protectedDocument);
        remove->setEnabled(edit->isEnabled());
        location.reset();
        if (index >= 0) {
            const auto &entry = m_book.definedNames.at(index);
            const int context = entry.scope.isEmpty() ? m_book.active : m_book.sheetIndex(entry.scope);
            location = resolvedFormulaRange(m_book, context, entry.formula);
        }
        jump->setEnabled(location && m_book.isSheetVisible(location->sheet));
    };
    const auto refresh = [&](int preferred) {
        const QSignalBlocker blocked(table);
        table->setRowCount(0);
        int preferredRow = -1;
        for (int index = 0; index < m_book.definedNames.size(); ++index) {
            const auto &entry = m_book.definedNames.at(index);
            if (entry.hidden)
                continue;
            const int row = table->rowCount();
            table->insertRow(row);
            const QStringList values{entry.name, entry.scope.isEmpty() ? uiText(u"工作簿") : entry.scope,
                                     u'=' + entry.formula, entry.comment};
            for (int column = 0; column < values.size(); ++column) {
                auto *item = new QTableWidgetItem(values.at(column));
                item->setToolTip(values.at(column));
                item->setData(Qt::UserRole, index);
                table->setItem(row, column, item);
            }
            if (index == preferred)
                preferredRow = row;
        }
        if (table->rowCount() > 0)
            table->selectRow(qMax(0, preferredRow));
        update();
    };
    connect(table, &QTableWidget::currentCellChanged, &dialog, update);
    connect(create, &QPushButton::clicked, &dialog, [&] {
        if (editDefinedName(-1))
            refresh(int(m_book.definedNames.size()) - 1);
    });
    connect(edit, &QPushButton::clicked, &dialog, [&] {
        const int index = selected();
        if (index >= 0 && editDefinedName(index))
            refresh(index);
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        const int index = selected();
        if (index < 0 || QMessageBox::question(&dialog, uiText(u"删除名称"),
               uiText(u"确定删除名称“%1”？").arg(m_book.definedNames.at(index).name),
               QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        auto next = m_book;
        if (next.removeDefinedName(index)) {
            pushWorkbook(uiText(u"删除名称"), std::move(next));
            refresh(qMin(index, int(m_book.definedNames.size()) - 1));
        }
    });
    connect(jump, &QPushButton::clicked, &dialog, [&] { dialog.accept(); });
    connect(table, &QTableWidget::cellDoubleClicked, &dialog, [&](int, int) {
        if (edit->isEnabled())
            edit->click();
        else if (jump->isEnabled())
            jump->click();
    });
    refresh(-1);
    if (dialog.exec() == QDialog::Accepted && location && m_book.isSheetVisible(location->sheet)) {
        switchSheet(location->sheet);
        m_view->selectRange(location->range);
        focusGrid();
        updateSelection();
    }
}

}
