#include "editor/SpreadsheetEditor.h"
#include "editor/SheetView.h"
#include "model/DataValidation.h"
#include "formula/References.h"
#include "model/NumberFormat.h"
#include "ui/UiLanguage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QMessageBox>
#include <QMenu>
#include <QToolButton>
#include <QPushButton>
#include <QVBoxLayout>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump {

bool SpreadsheetEditor::validateCellChanges(const QList<CellChange> &changes, const Workbook *working)
{
    QList<const CellChange *> checked;
    if (sheet().validations.isEmpty())
        return true;
    for (const auto &change : changes) {
        if (change.previous.value == change.next.value && change.previous.formula == change.next.formula)
            continue;
        const auto *rule = validationAt(sheet(), change.address);
        if (rule && rule->showError)
            checked.append(&change);
    }
    if (checked.isEmpty())
        return true;

    auto candidate = working ? *working : m_book;
    for (const auto &change : changes)
        candidate.sheets[candidate.active].setCell(change.address, change.next);
    const auto results = calculate(candidate);
    const auto title = uiText(u"数据验证");
    QString warning;
    bool informational = true;
    for (const auto *change : checked) {
        const auto &rule = *validationAt(sheet(), change->address);
        const auto value = calculatedValue(change->next, results, candidate.active, change->address);
        if (validCellValue(candidate, results, candidate.active, rule, change->address, value))
            continue;
        auto message = rule.error.isEmpty() ? uiText(u"%1 的输入不符合数据验证规则。").arg(change->address.name())
                                            : change->address.name() + u" — " + rule.error;
        if (!rule.errorTitle.isEmpty())
            message.prepend(rule.errorTitle + u"\n\n");
        if (rule.errorStyle == u"stop") {
            QMessageBox alert(QMessageBox::Warning, title, message, QMessageBox::Ok, this);
            alert.setTextFormat(Qt::PlainText);
            alert.exec();
            return false;
        }
        informational &= rule.errorStyle == u"information";
        if (warning.isEmpty())
            warning = message;
    }
    if (warning.isEmpty())
        return true;
    QMessageBox alert(informational ? QMessageBox::Information : QMessageBox::Warning, title,
                      warning + u"\n" + uiText(u"是否应用整次输入？"), QMessageBox::Yes | QMessageBox::No, this);
    alert.setTextFormat(Qt::PlainText);
    alert.setDefaultButton(QMessageBox::No);
    return alert.exec() == QMessageBox::Yes;
}

void SpreadsheetEditor::dataValidationDialog()
{
    if (m_book.protectedDocument || !finishEditing(true))
        return;
    const auto range = selection();
    if (!range.isValid() || m_view->selectedRanges().size() != 1) {
        emit notice(uiText(u"请选择一个连续区域。"));
        return;
    }
    DataValidation rule;
    if (const auto *existing = validationAt(sheet(), range.first)) {
        rule = *existing;
        const auto rows = range.first.row - existing->range.first.row;
        const auto columns = range.first.column - existing->range.first.column;
        rule.first = shiftFormula(rule.first, rows, columns);
        rule.second = shiftFormula(rule.second, rows, columns);
    }
    rule.range = range;
    const auto previous = rule;

    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"数据验证"));
    auto *outer = new QVBoxLayout(&dialog);
    auto *tabs = new QTabWidget(&dialog);
    outer->addWidget(tabs);
    auto *settings = new QWidget(tabs);
    tabs->addTab(settings, uiText(u"设置"));
    auto *layout = new QFormLayout(settings);
    layout->addRow(uiText(u"数据区域"), new QLabel(range.name(), &dialog));
    auto *type = new QComboBox(&dialog);
    type->setObjectName(u"validationType"_s);
    type->addItem(uiText(u"任何值"), QString{});
    type->addItem(uiText(u"序列"), u"list"_s);
    type->addItem(uiText(u"整数"), u"whole"_s);
    type->addItem(uiText(u"小数"), u"decimal"_s);
    type->addItem(uiText(u"日期"), u"date"_s);
    type->addItem(uiText(u"文本长度"), u"textLength"_s);
    type->addItem(uiText(u"自定义公式"), u"custom"_s);
    type->setCurrentIndex(qMax(0, type->findData(rule.type)));
    layout->addRow(uiText(u"允许"), type);
    auto *op = new QComboBox(&dialog);
    op->addItem(uiText(u"介于"), u"between"_s);
    op->addItem(uiText(u"不介于"), u"notBetween"_s);
    op->addItem(uiText(u"等于"), u"equal"_s);
    op->addItem(uiText(u"不等于"), u"notEqual"_s);
    op->addItem(uiText(u"大于"), u"greaterThan"_s);
    op->addItem(uiText(u"大于或等于"), u"greaterThanOrEqual"_s);
    op->addItem(uiText(u"小于"), u"lessThan"_s);
    op->addItem(uiText(u"小于或等于"), u"lessThanOrEqual"_s);
    op->setCurrentIndex(qMax(0, op->findData(rule.operation)));
    layout->addRow(uiText(u"比较方式"), op);
    const auto showBound = [&](const QString &bound) {
        bool numeric = false;
        const auto serial = bound.toDouble(&numeric);
        if (rule.type == u"date" && numeric && serial == std::floor(serial)) {
            const auto date = dateFromExcelSerial(serial, m_book.date1904);
            if (date.isValid())
                return date.toString(Qt::ISODate);
        }
        return bound;
    };
    auto *first = new QLineEdit(showBound(rule.first), &dialog);
    first->setObjectName(u"validationFirst"_s);
    auto *second = new QLineEdit(showBound(rule.second), &dialog);
    second->setObjectName(u"validationSecond"_s);
    first->setPlaceholderText(uiText(u"序列可输入逗号分隔的值，或输入 =A1:A5"));
    layout->addRow(uiText(u"来源或第一个值"), first);
    layout->addRow(uiText(u"第二个值"), second);
    auto *blank = new QCheckBox(uiText(u"忽略空白"), &dialog);
    blank->setChecked(rule.allowBlank);
    auto *dropdown = new QCheckBox(uiText(u"提供单元格下拉列表"), &dialog);
    dropdown->setChecked(rule.dropdown);
    layout->addRow(blank);
    layout->addRow(dropdown);
    auto *promptPage = new QWidget(tabs);
    auto *promptLayout = new QFormLayout(promptPage);
    tabs->addTab(promptPage, uiText(u"输入提示"));
    auto *showPrompt = new QCheckBox(uiText(u"选中单元格时显示提示"), promptPage);
    showPrompt->setObjectName(u"validationShowPrompt"_s);
    showPrompt->setChecked(rule.showPrompt);
    promptLayout->addRow(showPrompt);
    auto *promptTitle = new QLineEdit(rule.promptTitle, promptPage);
    promptTitle->setObjectName(u"validationPromptTitle"_s);
    promptTitle->setMaxLength(32);
    promptLayout->addRow(uiText(u"提示标题"), promptTitle);
    auto *prompt = new QPlainTextEdit(rule.prompt, promptPage);
    prompt->setObjectName(u"validationPromptText"_s);
    prompt->setMaximumHeight(90);
    promptLayout->addRow(uiText(u"提示内容"), prompt);

    auto *alertPage = new QWidget(tabs);
    auto *alertLayout = new QFormLayout(alertPage);
    tabs->addTab(alertPage, uiText(u"出错警告"));
    auto *alert = new QComboBox(alertPage);
    alert->setObjectName(u"validationAlertStyle"_s);
    alert->addItem(uiText(u"停止"), u"stop"_s);
    alert->addItem(uiText(u"警告"), u"warning"_s);
    alert->addItem(uiText(u"信息"), u"information"_s);
    alert->addItem(uiText(u"关闭错误提示"), QString{});
    alert->setCurrentIndex(qMax(0, alert->findData(rule.showError ? rule.errorStyle : QString{})));
    alertLayout->addRow(uiText(u"无效输入"), alert);
    auto *errorTitle = new QLineEdit(rule.errorTitle, alertPage);
    errorTitle->setObjectName(u"validationErrorTitle"_s);
    errorTitle->setMaxLength(32);
    alertLayout->addRow(uiText(u"错误标题"), errorTitle);
    auto *error = new QPlainTextEdit(rule.error, alertPage);
    error->setObjectName(u"validationErrorText"_s);
    error->setMaximumHeight(90);
    alertLayout->addRow(uiText(u"错误消息"), error);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    outer->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    outer->addWidget(buttons);
    const auto refresh = [=] {
        const auto kind = type->currentData().toString();
        const bool bounded = !kind.isEmpty() && kind != u"list" && kind != u"custom";
        op->setEnabled(bounded);
        first->setEnabled(!kind.isEmpty());
        second->setEnabled(bounded && op->currentData().toString().endsWith(u"between", Qt::CaseInsensitive));
        dropdown->setEnabled(kind == u"list");
        const bool hasRule = !kind.isEmpty();
        tabs->setTabEnabled(1, hasRule);
        tabs->setTabEnabled(2, hasRule);
        promptTitle->setEnabled(showPrompt->isChecked());
        prompt->setEnabled(showPrompt->isChecked());
        const bool showAlert = !alert->currentData().toString().isEmpty();
        errorTitle->setEnabled(showAlert);
        error->setEnabled(showAlert);
        first->setPlaceholderText(uiText(kind == u"date" ? u"YYYY-MM-DD 或公式" : kind == u"list"
            ? u"序列可输入逗号分隔的值，或输入 =A1:A5" : u""));
    };
    connect(type, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(op, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(alert, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(showPrompt, &QCheckBox::toggled, &dialog, refresh);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        rule.type = type->currentData().toString();
        rule.operation = op->currentData().toString();
        rule.first = first->text().trimmed();
        rule.second = second->isEnabled() ? second->text().trimmed() : QString{};
        if (!rule.type.isEmpty() && (rule.first.isEmpty() || (second->isEnabled() && rule.second.isEmpty()))) {
            status->setText(uiText(u"请填写验证条件。"));
            return;
        }
        if (rule.type == u"list" && !rule.first.startsWith(u'=') && !rule.first.startsWith(u'"')) {
            rule.first.replace(u'"', QString(2, u'"'));
            if (rule.first.size() > 253) {
                status->setText(uiText(u"直接输入的序列最多 253 个字符。可改用单元格区域。"));
                return;
            }
            rule.first = u'"' + rule.first + u'"';
        }
        if (rule.type == u"list" && rule.first.startsWith(u'"') && !rule.first.endsWith(u'"')) {
            status->setText(uiText(u"序列文本缺少结束引号。"));
            return;
        }
        for (auto *bound : {&rule.first, &rule.second}) {
            if (bound->startsWith(u'=')) {
                bound->remove(0, 1);
            } else if (rule.type == u"date" && bound->size() == 10 && bound->at(4) == u'-' && bound->at(7) == u'-') {
                const auto serial = excelDateSerial(QDate::fromString(*bound, Qt::ISODate), m_book.date1904);
                if (!serial) {
                    status->setText(uiText(u"请输入有效的日期。"));
                    return;
                }
                *bound = QString::number(*serial, 'g', 17);
            }
        }
        if (rule.type == u"list" && (rule.type != previous.type || rule.first != previous.first)) {
            const auto source = resolvedFormulaRange(m_book, m_book.active, rule.first);
            const bool rectangular = source && source->range.first.row != source->range.last.row
                && source->range.first.column != source->range.last.column;
            if (rectangular || !validationOptions(m_book, m_results, m_book.active, rule, range.first)) {
                status->setText(uiText(u"请输入逗号分隔的序列，或引用一行或一列单元格。"));
                return;
            }
        } else if (!rule.type.isEmpty() && rule.type != u"list") {
            const auto validFormula = [&](const QString &text, const QString &old) {
                return !text.isEmpty() && (text == old || canParseFormula(text));
            };
            if (!validFormula(rule.first, previous.first) || (second->isEnabled() && !validFormula(rule.second, previous.second))) {
                status->setText(uiText(u"公式无效或包含暂不支持的语法。"));
                return;
            }
            if (second->isEnabled()) {
                bool firstNumeric = false, secondNumeric = false;
                const auto lower = rule.first.toDouble(&firstNumeric);
                const auto upper = rule.second.toDouble(&secondNumeric);
                if (firstNumeric && secondNumeric && lower > upper) {
                    status->setText(uiText(u"请输入有效上下限，上限不能小于下限。"));
                    return;
                }
            }
        }
        rule.allowBlank = blank->isChecked();
        rule.dropdown = dropdown->isChecked();
        if (prompt->toPlainText().size() > 255 || error->toPlainText().size() > 225) {
            status->setText(uiText(u"输入提示最多 255 个字符，错误消息最多 225 个字符。"));
            return;
        }
        rule.promptTitle = promptTitle->text();
        rule.prompt = prompt->toPlainText();
        rule.showPrompt = showPrompt->isChecked();
        rule.errorTitle = errorTitle->text();
        rule.error = error->toPlainText();
        const auto style = alert->currentData().toString();
        rule.showError = !style.isEmpty();
        if (rule.showError)
            rule.errorStyle = style;
        if ((rule.type == u"list" || rule.type == u"custom") && rule.operation != u"between")
            rule.operation = u"between"_s;
        dialog.accept();
    });
    refresh();
    dialog.resize(470, 335);
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto next = m_book;
    auto &rules = next.sheets[next.active].validations;
    rules = validationsOutside(rules, range);
    if (!rule.type.isEmpty())
        rules.prepend(rule);
    if (rules != sheet().validations)
        pushWorkbook(uiText(u"数据验证"), std::move(next));
}

bool SpreadsheetEditor::chooseValidationValue()
{
    if (m_book.protectedDocument)
        return false;
    finishEditing();
    const auto address = sheet().anchor(m_view->currentAddress());
    const auto *rule = validationAt(sheet(), address);
    if (!rule || rule->type != u"list" || !rule->dropdown)
        return false;
    const auto options = validationOptions(m_book, m_results, m_book.active, *rule, address);
    if (!options || options->isEmpty()) {
        emit notice(uiText(u"该单元格没有可用的验证列表值。"));
        return true;
    }
    if (options->size() <= 25) {
        QMenu menu(this);
        for (const auto &value : *options) {
            auto *choice = menu.addAction(value);
            choice->setData(value);
        }
        const auto origin = m_validationChooser->mapToGlobal(QPoint(0, m_validationChooser->height()));
        if (const auto *choice = menu.exec(origin))
            editCell(address, u'\'' + choice->data().toString());
        return true;
    }
    bool accepted = false;
    const auto value = QInputDialog::getItem(this, uiText(u"选择列表值"), address.name(), *options, 0, false, &accepted);
    if (accepted)
        editCell(address, u'\'' + value);
    return true;
}

}
