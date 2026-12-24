#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetModel.h"
#include "editor/SheetView.h"
#include "formula/FunctionCatalog.h"
#include "formula/References.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>
#include <tuple>

using namespace Qt::StringLiterals;

namespace hump {

void SpreadsheetEditor::rememberFunction(const QString &name)
{
    m_recentFunctions.removeAll(name);
    m_recentFunctions.prepend(name);
    if (m_recentFunctions.size() > 12)
        m_recentFunctions.removeLast();
}

void SpreadsheetEditor::insertFunction(const QString &name)
{
    const auto *function = functionInfo(name);
    if (!function || m_book.protectedDocument)
        return;
    finishEditing();
    const auto range = selection();
    if (!m_view->currentAddress().isValid())
        return;
    rememberFunction(function->name.toString());
    if (function->usesSelection && m_view->selectedRanges().size() == 1 && range.size() > 1 && range.last.row + 1 < MaxRows) {
        const Address below{range.last.row + 1, range.first.column};
        if (!sheet().cell(below).hasContent() && !sheet().mergeAt(below)) {
            m_view->selectRange({below, below});
            editCell(below, u"=%1(%2)"_s.arg(function->name, range.name()));
            focusGrid();
            return;
        }
    }
    const auto prefix = u"=%1("_s.arg(function->name);
    const QString arguments(qMax(0, function->required - 1), u',');
    m_formula->setFocus();
    m_formula->setText(prefix + arguments + u')');
    m_formula->setCursorPosition(function->required == 0 ? int(m_formula->text().size()) : int(prefix.size()));
    m_formula->setModified(true);
    emit notice(u"%1(%2)"_s.arg(function->name, function->parameters));
}

void SpreadsheetEditor::chooseFunction()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"插入函数"));
    dialog.resize(460, 380);
    auto *layout = new QFormLayout(&dialog);
    auto *query = new QLineEdit(&dialog);
    query->setObjectName(u"functionSearch"_s);
    query->setPlaceholderText(uiText(u"输入函数名称或用途"));
    layout->addRow(uiText(u"搜索"), query);
    auto *category = new QComboBox(&dialog);
    category->addItem(uiText(u"全部函数"), -1);
    category->addItem(uiText(u"最近使用"), -2);
    for (auto group : {FunctionCategory::Finance, FunctionCategory::Logic, FunctionCategory::Text,
                       FunctionCategory::Date, FunctionCategory::Lookup, FunctionCategory::Math, FunctionCategory::Statistics})
        category->addItem(functionCategoryName(group).toString(), int(group));
    layout->addRow(uiText(u"类别"), category);
    auto *list = new QListWidget(&dialog);
    list->setObjectName(u"functionChoices"_s);
    list->setAccessibleName(uiText(u"函数列表"));
    layout->addRow(list);
    auto *signature = new QLabel(&dialog);
    signature->setWordWrap(true);
    layout->addRow(signature);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    auto *accept = buttons->button(QDialogButtonBox::Ok);
    const auto describe = [=](QListWidgetItem *current) {
        const auto *function = current ? functionInfo(current->data(Qt::UserRole).toString()) : nullptr;
        signature->setText(function ? u"%1(%2)"_s.arg(function->name, function->parameters) : uiText(u"未找到匹配的函数。"));
        accept->setEnabled(function != nullptr);
    };
    const auto refresh = [&] {
        const auto filter = query->text().trimmed();
        const int group = category->currentData().toInt();
        const auto previous = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : u"SUM"_s;
        list->clear();
        const auto append = [&](const FunctionInfo &function) {
            if (!function.name.contains(filter, Qt::CaseInsensitive) && !function.description.contains(filter, Qt::CaseInsensitive))
                return;
            auto *item = new QListWidgetItem(u"%1　%2"_s.arg(function.name, function.description), list);
            item->setData(Qt::UserRole, function.name.toString());
            if (function.name == previous)
                list->setCurrentItem(item);
        };
        if (group == -2) {
            for (const auto &name : std::as_const(m_recentFunctions)) {
                if (const auto *function = functionInfo(name))
                    append(*function);
            }
        } else {
            for (const auto &function : functionCatalog()) {
                if (group == -1 || int(function.category) == group)
                    append(function);
            }
            list->sortItems();
        }
        if (!list->currentItem() && list->count())
            list->setCurrentRow(0);
        describe(list->currentItem());
    };
    connect(list, &QListWidget::currentItemChanged, &dialog, describe);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    connect(query, &QLineEdit::textChanged, &dialog, refresh);
    connect(category, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    query->setFocus();
    if (dialog.exec() == QDialog::Accepted && list->currentItem())
        insertFunction(list->currentItem()->data(Qt::UserRole).toString());
}

void SpreadsheetEditor::recalculateCurrentSheet()
{
    finishEditing();
    m_results = calculateSheet(m_book, m_book.active, m_results);
    updateFilteredRows();
    m_model->refresh();
    updateSelection();
    emit notice(uiText(u"工作表“%1”已重算。").arg(sheet().name));
}

void SpreadsheetEditor::clearFormulaTrace()
{
    m_view->setFormulaTrace();
}

void SpreadsheetEditor::traceFormula(bool dependents)
{
    finishEditing();
    const auto origin = sheet().anchor(m_view->currentAddress());
    if (!origin.isValid())
        return;
    QList<SheetReference> matches;
    if (dependents) {
        for (int index = 0; index < m_book.sheets.size(); ++index) {
            const auto &cells = m_book.sheets.at(index).cells();
            for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
                if (it->formula.isEmpty())
                    continue;
                const auto references = resolvedFormulaReferences(m_book, index, it->formula);
                if (std::any_of(references.cbegin(), references.cend(), [&](const SheetReference &ref) {
                    return ref.sheet == m_book.active && ref.range.contains(origin);
                })) {
                    const auto address = Address::fromKey(it.key());
                    matches.append({index, {address, address}});
                }
            }
        }
    } else {
        matches = resolvedFormulaReferences(m_book, m_book.active, sheet().cell(origin).formula);
    }

    std::sort(matches.begin(), matches.end(), [](const SheetReference &a, const SheetReference &b) {
        return std::tuple(a.sheet, a.range.first.key(), a.range.last.key())
            < std::tuple(b.sheet, b.range.first.key(), b.range.last.key());
    });
    matches.erase(std::unique(matches.begin(), matches.end()), matches.end());
    QList<Range> local;
    QList<FormulaLocation> otherSheets;
    for (const auto &match : matches) {
        if (match.sheet == m_book.active) {
            if (local.size() < 256)
                local.append(match.range);
        } else if (otherSheets.size() < 1000) {
            otherSheets.append({match.sheet, match.range, {}});
        }
    }
    if (matches.size() > local.size() + otherSheets.size())
        emit notice(uiText(u"已达到追踪结果的显示上限。"));
    m_view->setFormulaTrace(origin, std::move(local), dependents);
    if (!otherSheets.isEmpty()) {
        showFormulaLocations(dependents ? uiText(u"跨工作表的从属单元格") : uiText(u"跨工作表的引用单元格"), otherSheets);
    } else if (matches.isEmpty()) {
        emit notice(dependents ? uiText(u"没有其他公式直接引用此单元格。") : uiText(u"当前公式没有可追踪的单元格引用。"));
    }
}

void SpreadsheetEditor::checkFormulaErrors()
{
    if (!finishEditing(true))
        return;
    const auto cacheFallbacks = cachedFormulaCells(m_book);
    QList<FormulaLocation> errors;
    QList<FormulaLocation> cached;
    constexpr int Limit = 1000;
    for (int offset = 0; offset < m_book.sheets.size() && errors.size() < Limit; ++offset) {
        const int index = (m_book.active + offset) % int(m_book.sheets.size());
        const auto &cells = m_book.sheets.at(index).cells();
        for (auto it = cells.cbegin(); it != cells.cend() && errors.size() < Limit; ++it) {
            if (it->formula.isEmpty())
                continue;
            const auto address = Address::fromKey(it.key());
            const auto value = calculatedValue(it.value(), m_results, index, address);
            if (cacheFallbacks.at(index).contains(it.key())) {
                if (cached.size() < Limit) {
                    cached.append({index, {address, address},
                                   u"%1 %2　%3"_s.arg(uiText(u"使用文件缓存，公式未能重算。"),
                                                       value.display(), it->entry().left(190))});
                }
                continue;
            }
            if (value.type != Value::Error)
                continue;
            auto detail = u"%1　%2"_s.arg(value.text, it->entry().left(190));
            if (value.text == u"#NAME?")
                detail += u"　"_s + uiText(u"检查公式中的名称或函数。");
            else if (value.text == u"#REF!")
                detail += u"　"_s + uiText(u"检查名称或公式所引用的区域。");
            else if (value.text == u"#CIRC!")
                detail += u"　"_s + uiText(u"公式或定义名称包含循环引用。");
            errors.append({index, {address, address}, std::move(detail)});
        }
    }
    if (errors.isEmpty() && cached.isEmpty()) {
        emit notice(uiText(u"工作簿中没有发现公式错误。"));
        return;
    }
    const auto total = errors.size() + cached.size();
    errors.append(cached.sliced(0, qMin(qsizetype(Limit) - errors.size(), cached.size())));
    if (total >= Limit)
        emit notice(uiText(u"最多显示 1,000 项公式检查结果。"));
    showFormulaLocations(uiText(u"公式错误检查"), errors);
}

void SpreadsheetEditor::showFormulaLocations(const QString &title, const QList<FormulaLocation> &locations)
{
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(520, 320);
    auto *layout = new QVBoxLayout(&dialog);
    auto *list = new QListWidget(&dialog);
    list->setObjectName(u"formulaLocations"_s);
    list->setAccessibleName(title);
    for (const auto &entry : locations) {
        const auto label = entry.sheet == m_book.active ? entry.range.name()
            : u"%1!%2"_s.arg(m_book.sheets.at(entry.sheet).name, entry.range.name());
        const auto text = entry.detail.isEmpty() ? label : label + u"　"_s + entry.detail;
        auto *item = new QListWidgetItem(text, list);
        item->setToolTip(m_book.isSheetVisible(entry.sheet) ? text : text + u"　"_s + uiText(u"目标工作表已隐藏。"));
    }
    layout->addWidget(list);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *jump = buttons->addButton(uiText(u"定位"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, [&] {
        if (jump->isEnabled())
            dialog.accept();
    });
    connect(list, &QListWidget::currentRowChanged, &dialog, [&](int row) {
        jump->setEnabled(row >= 0 && m_book.isSheetVisible(locations.at(row).sheet));
    });
    list->setCurrentRow(0);
    list->setFocus();
    if (dialog.exec() == QDialog::Accepted && list->currentRow() >= 0 && jump->isEnabled()) {
        const auto &entry = locations.at(list->currentRow());
        switchSheet(entry.sheet);
        m_view->selectRange(entry.range);
        focusGrid();
    }
}

}
