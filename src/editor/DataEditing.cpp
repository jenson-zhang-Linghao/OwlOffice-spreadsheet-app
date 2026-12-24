#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetView.h"
#include "io/csv/DelimitedText.h"
#include "formula/References.h"
#include "model/HomeFormats.h"
#include "model/NumberFormat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QColorDialog>
#include <QDataStream>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QIODevice>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <algorithm>
#include <array>
#include <cmath>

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
    struct Level { QComboBox *column; QComboBox *order; };
    QList<Level> levels;
    auto *levelsLayout = new QFormLayout;
    layout->addRow(levelsLayout);
    auto *add = new QPushButton(uiText(u"添加排序级别"), &dialog);
    layout->addRow(add);
    const auto populate = [&](QComboBox &box, bool required, int selected) {
        box.clear();
        if (!required)
            box.addItem(uiText(u"无"), -1);
        for (int column = range.first.column; column <= range.last.column; ++column)
            box.addItem(columnLabel(sheet(), range.first.row, column, headers->isChecked()), column);
        box.setCurrentIndex(qMax(0, box.findData(selected)));
    };
    const auto appendLevel = [&] {
        const auto index = levels.size();
        auto *column = new QComboBox(&dialog);
        auto *order = new QComboBox(&dialog);
        order->addItems({uiText(u"升序"), uiText(u"降序")});
        if (index < 2)
            column->setObjectName(index == 0 ? u"sortPrimaryColumn"_s : u"sortSecondaryColumn"_s);
        auto *row = new QHBoxLayout;
        row->addWidget(column, 1);
        row->addWidget(order);
        levelsLayout->addRow(uiText(u"关键字 %1").arg(index + 1), row);
        levels.append(Level{column, order});
        connect(column, &QComboBox::currentIndexChanged, &dialog,
                [column, order] { order->setEnabled(column->currentData().toInt() >= 0); });
        populate(*column, index == 0, index == 0 ? m_view->currentAddress().column : -1);
        add->setEnabled(levels.size() < qMin(64, range.last.column - range.first.column + 1));
    };
    appendLevel();
    if (range.first.column != range.last.column)
        appendLevel();
    connect(add, &QPushButton::clicked, &dialog, appendLevel);
    connect(headers, &QCheckBox::toggled, &dialog, [&] {
        for (int i = 0; i < levels.size(); ++i)
            populate(*levels.at(i).column, i == 0, levels.at(i).column->currentData().toInt());
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QList<std::pair<int, bool>> keys;
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        keys.clear();
        QSet<int> used;
        for (const auto &level : levels) {
            const auto column = level.column->currentData().toInt();
            if (column < 0)
                continue;
            if (used.contains(column)) {
                QMessageBox::information(&dialog, uiText(u"自定义排序"), uiText(u"每个排序级别请选择不同的列。"));
                return;
            }
            used.insert(column);
            keys.append({column, level.order->currentIndex() == 1});
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    range.first.row += int(headers->isChecked());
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
    auto *preview = new QLabel(&dialog);
    preview->setObjectName(u"duplicatePreview"_s);
    layout->insertRow(layout->rowCount() - 1, preview);
    QList<int> kept;
    int removed = 0;
    const auto refresh = [&] {
        const auto compare = selectedColumns();
        kept.clear();
        removed = 0;
        QSet<QByteArray> seen;
        const auto first = range.first.row + int(headers->isChecked());
        for (int row = first; !compare.isEmpty() && row <= range.last.row; ++row) {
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
            if (seen.contains(key))
                ++removed;
            else {
                seen.insert(std::move(key));
                kept.append(row);
            }
        }
        preview->setText(uiText(u"将删除 %1 行，保留 %2 行。").arg(removed).arg(kept.size()));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(removed > 0);
    };
    connect(columns, &QListWidget::itemChanged, &dialog, refresh);
    connect(headers, &QCheckBox::toggled, &dialog, [&](bool checked) {
        const QSignalBlocker blocked(columns);
        for (int index = 0; index < columns->count(); ++index)
            columns->item(index)->setText(columnLabel(sheet(), range.first.row, range.first.column + index, checked));
        refresh();
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return;
    range.first.row += int(headers->isChecked());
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

void SpreadsheetEditor::splitColumn()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto range = selection();
    if (!range.isValid() || range.first.column != range.last.column || range.size() > EditLimit
        || m_view->selectedRanges().size() != 1 || sheet().intersectsMerge(range)) {
        emit notice(uiText(u"请选择一列中没有合并单元格的连续区域。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"分列"));
    auto *layout = new QFormLayout(&dialog);
    auto *separator = new QComboBox(&dialog);
    separator->addItem(uiText(u"逗号"), u","_s);
    separator->addItem(uiText(u"制表符"), u"\t"_s);
    separator->addItem(uiText(u"分号"), u";"_s);
    separator->addItem(uiText(u"自定义"), QString{});
    auto *custom = new QLineEdit(&dialog);
    custom->setObjectName(u"splitCustomDelimiter"_s);
    custom->setMaxLength(1);
    layout->addRow(uiText(u"分隔符"), separator);
    layout->addRow(uiText(u"自定义字符"), custom);
    auto *preview = new QLabel(&dialog);
    preview->setTextFormat(Qt::PlainText);
    layout->addRow(uiText(u"首行预览"), preview);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    const auto delimiter = [=] {
        const auto standard = separator->currentData().toString();
        return standard.isEmpty() ? (custom->text().isEmpty() ? QChar{} : custom->text().front()) : standard.front();
    };
    const auto fieldsAt = [&](int row, QStringList &fields, QString &error) {
        const Address address{row, range.first.column};
        const auto value = calculatedValue(sheet().cell(address), m_results, m_book.active, address);
        if (value.type != Value::Text) {
            error = uiText(u"分列要求源区域为文本或空白。");
            return value.type == Value::Blank;
        }
        TextRows rows;
        if (!parseDelimited(value.text, delimiter(), rows, error, MaxColumns) || rows.size() > 1) {
            if (error.isEmpty())
                error = uiText(u"分列源单元格包含多行数据。");
            return false;
        }
        fields = rows.value(0);
        return true;
    };
    const auto refresh = [&] {
        custom->setEnabled(separator->currentData().toString().isEmpty());
        QStringList fields;
        QString error;
        const bool valid = !delimiter().isNull() && delimiter() != u'"' && fieldsAt(range.first.row, fields, error);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(valid);
        preview->setText(valid ? fields.join(u"  |  ").left(180) : error);
    };
    connect(separator, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(custom, &QLineEdit::textChanged, &dialog, refresh);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return;

    QList<CellChange> changes;
    bool overwrite = false;
    int lastColumn = range.first.column;
    for (int row = range.first.row; row <= range.last.row; ++row) {
        QStringList fields;
        QString error;
        if (!fieldsAt(row, fields, error)) {
            emit notice(error);
            return;
        }
        for (int offset = 0; offset < fields.size(); ++offset) {
            const Address address{row, range.first.column + offset};
            if (!address.isValid() || sheet().mergeAt(address) || changes.size() >= EditLimit) {
                emit notice(uiText(u"分列结果超出范围或包含合并单元格。"));
                return;
            }
            const auto before = sheet().cell(address);
            auto after = before;
            after.value = fields.at(offset).isEmpty() ? Value{} : Value::string(fields.at(offset));
            after.formula.clear();
            after.savedResult = {};
            overwrite |= offset > 0 && before.hasContent();
            lastColumn = qMax(lastColumn, address.column);
            changes.append({address, before, after});
        }
    }
    if (overwrite && QMessageBox::question(this, uiText(u"分列"), uiText(u"分列将覆盖右侧已有的数据。是否继续？"))
            != QMessageBox::Yes)
        return;
    if (pushChanges(uiText(u"分列"), std::move(changes)))
        m_view->selectRange({range.first, {range.last.row, lastColumn}});
}

namespace {

enum class FilterMode { Automatic, Number, Date };

std::optional<double> filterNumber(QStringView text)
{
    text = text.trimmed();
    const bool percent = text.endsWith(u'%');
    if (percent)
        text.chop(1);
    bool ok = false;
    const auto number = text.toDouble(&ok);
    return ok && std::isfinite(number) ? std::optional(percent ? number / 100 : number) : std::nullopt;
}

std::optional<DateFilterGroup> filterDate(QStringView text)
{
    const auto parts = text.trimmed().toString().split(u'-');
    if (parts.isEmpty() || parts.size() > 3 || parts.first().size() != 4)
        return std::nullopt;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if ((i > 0 && parts.at(i).size() != 2) || !std::ranges::all_of(parts.at(i), [](QChar digit) {
                return digit >= u'0' && digit <= u'9';
            }))
            return std::nullopt;
    }
    const DateFilterGroup group{parts.first().toInt(), parts.value(1).toInt(), parts.value(2).toInt()};
    if ((parts.size() > 1 && !group.month) || (parts.size() > 2 && !group.day) || !validDateFilterGroup(group))
        return std::nullopt;
    return group;
}

QString filterDateText(DateFilterGroup group)
{
    const QDate date(group.year, qMax(1, group.month), qMax(1, group.day));
    return date.toString(group.day ? u"yyyy-MM-dd"_s : group.month ? u"yyyy-MM"_s : u"yyyy"_s);
}

QDate dateStart(DateFilterGroup group)
{
    return {group.year, qMax(1, group.month), qMax(1, group.day)};
}

QDate dateEnd(DateFilterGroup group)
{
    const auto date = dateStart(group);
    return group.day ? date.addDays(1) : group.month ? date.addMonths(1) : date.addYears(1);
}

}

void SpreadsheetEditor::filterConditions(int column)
{
    const auto &filter = sheet().filter;
    if (m_book.protectedDocument || !filter.range.isValid()
        || column < filter.range.first.column || column > filter.range.last.column)
        return;
    const auto previous = filter.conditions.value(column);
    auto firstRule = previous.criteria.value(0);
    auto secondRule = previous.criteria.value(1);
    const auto dateGroups = filter.dates.value(column);
    auto initialMode = FilterMode::Automatic;
    if (!dateGroups.isEmpty() && dateGroups.size() == 1 && !filter.values.contains(column)) {
        initialMode = FilterMode::Date;
        firstRule = {u"equal"_s, filterDateText(dateGroups.first())};
    } else {
        bool dateColumn = false;
        const int end = qMin(filter.range.last.row, filter.range.first.row + 128);
        for (int row = filter.range.first.row + 1; row <= end && !dateColumn; ++row) {
            const auto cell = sheet().cell({row, column});
            const auto format = numberFormatKind(m_book.style(cell.style).numberFormat);
            dateColumn = format == NumberFormatKind::Date || format == NumberFormatKind::DateTime;
        }
        const auto dateOperand = [&](const FilterCriterion &criterion, int offset = 0) {
            const auto serial = filterNumber(criterion.operand);
            if (!serial || std::floor(*serial) != *serial)
                return QString{};
            const auto date = dateFromExcelSerial(*serial, m_book.date1904);
            return date.isValid() ? date.addDays(offset).toString(Qt::ISODate) : QString{};
        };
        if (dateColumn && previous.criteria.isEmpty()) {
            initialMode = FilterMode::Date;
        } else if (dateColumn && previous.criteria.size() == 2) {
            const bool between = previous.all && firstRule.operation == u"greaterThanOrEqual" && secondRule.operation == u"lessThan";
            const bool outside = !previous.all && firstRule.operation == u"lessThan" && secondRule.operation == u"greaterThanOrEqual";
            const auto firstDate = dateOperand(firstRule);
            const auto lastDate = dateOperand(secondRule, -1);
            if ((between || outside) && !firstDate.isEmpty() && !lastDate.isEmpty()) {
                initialMode = FilterMode::Date;
                firstRule = {between ? u"between"_s : u"notBetween"_s, firstDate};
                secondRule = {{}, lastDate};
            }
        } else if (dateColumn && previous.criteria.size() == 1
                   && (firstRule.operation == u"lessThan" || firstRule.operation == u"greaterThanOrEqual")) {
            const auto date = dateOperand(firstRule);
            if (!date.isEmpty()) {
                initialMode = FilterMode::Date;
                firstRule.operand = date;
            }
        }
        if (initialMode == FilterMode::Automatic && !previous.criteria.isEmpty()
            && std::ranges::all_of(previous.criteria, [](const auto &rule) { return filterNumber(rule.operand).has_value(); }))
            initialMode = FilterMode::Number;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"条件筛选…"));
    auto *layout = new QFormLayout(&dialog);
    auto *mode = new QComboBox(&dialog);
    mode->setObjectName(u"filterMode"_s);
    mode->addItems({uiText(u"常规筛选"), uiText(u"数值筛选"), uiText(u"日期筛选")});
    mode->setCurrentIndex(int(initialMode));
    layout->addRow(uiText(u"筛选类型"), mode);
    struct FilterRow {
        QWidget *container;
        QComboBox *op;
        QLineEdit *value;
    };
    const auto addRow = [&](QStringView name, const FilterCriterion &rule, const QString &id) {
        auto *row = new QWidget(&dialog);
        auto *fields = new QHBoxLayout(row);
        fields->setContentsMargins(0, 0, 0, 0);
        auto *op = new QComboBox(row);
        op->setObjectName(u"filterOperator"_s + id);
        auto *value = new QLineEdit(rule.operand, row);
        value->setObjectName(u"filterOperand"_s + id);
        fields->addWidget(op);
        fields->addWidget(value, 1);
        layout->addRow(uiText(name), row);
        return FilterRow{row, op, value};
    };
    const auto first = addRow(u"条件", firstRule, u"1"_s);
    auto *combine = new QComboBox(&dialog);
    combine->addItems({uiText(u"同时满足"), uiText(u"满足其一")});
    combine->setCurrentIndex(previous.all ? 0 : 1);
    layout->addRow(uiText(u"组合方式"), combine);
    const auto second = addRow(u"第二个条件或上限", secondRule, u"2"_s);
    auto *error = new QLabel(&dialog);
    error->setWordWrap(true);
    layout->addRow(error);
    const auto type = [&] { return FilterMode(mode->currentIndex()); };
    const auto isRange = [&] { return first.op->currentData().toString().endsWith(u"between", Qt::CaseInsensitive); };
    const auto refresh = [&] {
        const bool dates = type() == FilterMode::Date;
        const auto operation = first.op->currentData().toString();
        layout->setRowVisible(combine, !dates && !isRange());
        layout->setRowVisible(second.container, !dates || isRange());
        second.op->setVisible(!isRange());
        first.value->setEnabled(operation != u"blank" && operation != u"nonBlank");
        const auto auxiliary = second.op->currentData().toString();
        second.value->setEnabled(isRange() || (!auxiliary.isEmpty() && auxiliary != u"blank" && auxiliary != u"nonBlank"));
        const auto hint = uiText(dates ? u"YYYY、YYYY-MM 或 YYYY-MM-DD" : u"例如 125 或 25%");
        first.value->setPlaceholderText(hint);
        second.value->setPlaceholderText(hint);
    };
    const auto loadOperators = [&](QComboBox *op, const QString &current, bool optional) {
        const QSignalBlocker blocker(op);
        op->clear();
        if (optional)
            op->addItem(uiText(u"无"), QString{});
        for (const auto &[label, value] : {
            std::pair{u"等于", u"equal"}, {u"不等于", u"notEqual"}, {u"大于", u"greaterThan"},
            {u"大于或等于", u"greaterThanOrEqual"}, {u"小于", u"lessThan"}, {u"小于或等于", u"lessThanOrEqual"}})
            op->addItem(uiText(label), QString(value));
        if (type() == FilterMode::Automatic) {
            for (const auto &[label, value] : {std::pair{u"包含", u"contains"}, {u"开头为", u"starts"},
                {u"结尾为", u"ends"}, {u"空白", u"blank"}, {u"非空白", u"nonBlank"}})
                op->addItem(uiText(label), QString(value));
        } else if (!optional) {
            op->addItem(uiText(u"介于"), u"between"_s);
            op->addItem(uiText(u"不介于"), u"notBetween"_s);
        }
        op->setCurrentIndex(qMax(0, op->findData(current)));
    };
    loadOperators(first.op, firstRule.operation, false);
    loadOperators(second.op, secondRule.operation, true);
    connect(mode, &QComboBox::currentIndexChanged, &dialog, [&] {
        loadOperators(first.op, first.op->currentData().toString(), false);
        loadOperators(second.op, second.op->currentData().toString(), true);
        refresh();
    });
    connect(first.op, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(second.op, &QComboBox::currentIndexChanged, &dialog, refresh);
    refresh();

    auto next = sheet().filter;
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        CustomFilter rules{.all = combine->currentIndex() == 0};
        const auto operation = first.op->currentData().toString();
        const auto put = [&](QString op, double value) { rules.criteria.append({std::move(op), QString::number(value, 'g', 17)}); };
        if (type() == FilterMode::Date) {
            const auto lower = filterDate(first.value->text());
            const auto upper = isRange() ? filterDate(second.value->text()) : lower;
            if (!lower || !upper || dateStart(*lower) >= dateEnd(*upper)) {
                error->setText(uiText(u"请输入有效日期，结束日期不能早于开始日期。"));
                return;
            }
            if (operation == u"equal" && dateGroups.size() == 1 && dateGroups.first() == *lower
                && !filter.values.contains(column)) {
                dialog.accept();
                return;
            }
            const auto from = *excelDateSerial(dateStart(*lower), m_book.date1904);
            const auto to = *excelDateSerial(dateEnd(*upper), m_book.date1904);
            if (operation == u"equal" || operation == u"between" || operation == u"notEqual" || operation == u"notBetween") {
                rules.all = operation == u"equal" || operation == u"between";
                put(rules.all ? u"greaterThanOrEqual"_s : u"lessThan"_s, from);
                put(rules.all ? u"lessThan"_s : u"greaterThanOrEqual"_s, to);
            } else if (operation.startsWith(u"greater")) {
                put(u"greaterThanOrEqual"_s, operation == u"greaterThan" ? to : from);
            } else {
                put(u"lessThan"_s, operation == u"lessThanOrEqual" ? to : from);
            }
        } else if (isRange()) {
            const auto lower = filterNumber(first.value->text());
            const auto upper = filterNumber(second.value->text());
            if (!lower || !upper || *lower > *upper) {
                error->setText(uiText(u"请输入有效上下限，上限不能小于下限。"));
                return;
            }
            rules.all = operation == u"between";
            put(rules.all ? u"greaterThanOrEqual"_s : u"lessThan"_s, *lower);
            put(rules.all ? u"lessThanOrEqual"_s : u"greaterThan"_s, *upper);
        } else {
            for (const auto &row : {first, second}) {
                auto op = row.op->currentData().toString();
                auto operand = row.value->text();
                if (op.isEmpty())
                    continue;
                if (type() == FilterMode::Number) {
                    const auto value = filterNumber(operand);
                    if (!value) {
                        error->setText(uiText(u"请输入有效数值。"));
                        return;
                    }
                    put(std::move(op), *value);
                    continue;
                }
                if (op == u"blank" || op == u"nonBlank") {
                    operand.clear();
                    op = op == u"blank" ? u"equal"_s : u"notEqual"_s;
                } else if (op == u"contains" || op == u"starts" || op == u"ends") {
                    if (operand.trimmed().isEmpty()) {
                        error->setText(uiText(u"请输入有效的范围和条件。"));
                        return;
                    }
                    operand.replace(u"~"_s, u"~~"_s).replace(u"*"_s, u"~*"_s).replace(u"?"_s, u"~?"_s);
                    if (op != u"starts")
                        operand.prepend(u'*');
                    if (op != u"ends")
                        operand.append(u'*');
                    op = u"equal"_s;
                } else if (const auto serial = excelDateSerial(QDate::fromString(operand.trimmed(), Qt::ISODate), m_book.date1904)) {
                    operand = QString::number(*serial, 'g', 17);
                } else if (operand.endsWith(u'%')) {
                    if (const auto value = filterNumber(operand))
                        operand = QString::number(*value, 'g', 17);
                }
                rules.criteria.append({std::move(op), std::move(operand)});
            }
        }
        if (rules.criteria.size() == 1)
            rules.all = true;
        next.clearColumn(column);
        if (!rules.criteria.isEmpty())
            next.conditions.insert(column, std::move(rules));
        dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted)
        pushFilter(uiText(u"条件筛选…"), std::move(next));
}

namespace {

using Kind = ConditionalFormat::Kind;
constexpr std::array<QStringView, 8> RuleNames{u"大于", u"小于", u"介于", u"等于",
    u"文本包含", u"重复值", u"红黄绿色阶", u"使用公式"};

QString describeRule(const ConditionalFormat &rule)
{
    const auto kind = uiText(RuleNames.at(size_t(rule.kind)));
    switch (rule.kind) {
    case Kind::Expression: return kind + u"  =" + rule.formula;
    case Kind::Text: return kind + u"  " + rule.text;
    case Kind::Between: return kind + u"  %1 – %2"_s.arg(rule.first, 0, 'g', 12).arg(rule.second, 0, 'g', 12);
    case Kind::Duplicate:
    case Kind::ColorScale: return kind;
    default: return kind + u"  " + QString::number(rule.first, 'g', 12);
    }
}

std::optional<ConditionalFormat> editCondition(QWidget *parent, ConditionalFormat rule)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText(u"编辑规则…"));
    auto *form = new QFormLayout(&dialog);
    auto *area = new QLineEdit(rule.range.name(), &dialog);
    area->setObjectName(u"conditionalRange"_s);
    form->addRow(uiText(u"应用范围"), area);
    auto *type = new QComboBox(&dialog);
    type->setObjectName(u"conditionalType"_s);
    for (const auto label : RuleNames)
        type->addItem(uiText(label));
    type->setCurrentIndex(int(rule.kind));
    form->addRow(uiText(u"规则类型"), type);

    auto *first = new QLineEdit(&dialog);
    first->setObjectName(u"conditionalOperand"_s);
    first->setMaxLength(MaxCellText);
    first->setText(rule.kind == Kind::Expression ? u'=' + rule.formula
        : rule.kind == Kind::Text ? rule.text : QString::number(rule.first, 'g', 17));
    auto *firstLabel = new QLabel(&dialog);
    firstLabel->setBuddy(first);
    form->addRow(firstLabel, first);
    auto *second = new QLineEdit(QString::number(rule.second, 'g', 17), &dialog);
    form->addRow(uiText(u"上限"), second);

    const auto color = [&](QStringView label, QColor &value) {
        auto *button = new QPushButton(value.isValid() ? value.name() : uiText(u"默认"), &dialog);
        form->addRow(uiText(label), button);
        QObject::connect(button, &QPushButton::clicked, &dialog, [&value, button, &dialog] {
            const auto picked = QColorDialog::getColor(value, &dialog);
            if (picked.isValid()) {
                value = picked;
                button->setText(picked.name());
            }
        });
        return button;
    };
    const auto originalFill = rule.fill;
    const auto originalForeground = rule.foreground;
    const auto originalFormula = rule.formula;
    auto *fill = color(u"填充颜色", rule.fill);
    auto *foreground = color(u"字体颜色", rule.foreground);
    auto *low = color(u"最小值颜色", rule.low);
    auto *middle = color(u"中间值颜色", rule.middle);
    auto *high = color(u"最大值颜色", rule.high);
    auto *stop = new QCheckBox(uiText(u"如果为真则停止"), &dialog);
    stop->setObjectName(u"conditionalStop"_s);
    stop->setChecked(rule.stopIfTrue);
    form->addRow(stop);
    auto *message = new QLabel(&dialog);
    message->setWordWrap(true);
    form->addRow(message);
    const auto refresh = [&] {
        const auto kind = Kind(type->currentIndex());
        const bool scale = kind == Kind::ColorScale;
        const bool expression = kind == Kind::Expression;
        form->setRowVisible(first, !scale && kind != Kind::Duplicate);
        firstLabel->setText(uiText(expression ? u"公式" : kind == Kind::Text ? u"要匹配的文字"
            : kind == Kind::Between ? u"下限" : u"比较数值"));
        first->setPlaceholderText(expression ? uiText(u"相对于应用范围左上角，例如 =$B2>100") : QString{});
        form->setRowVisible(second, kind == Kind::Between);
        form->setRowVisible(fill, !scale);
        form->setRowVisible(foreground, !scale);
        form->setRowVisible(low, scale);
        form->setRowVisible(middle, scale && rule.middle.isValid());
        form->setRowVisible(high, scale);
        form->setRowVisible(stop, !scale);
    };
    QObject::connect(type, &QComboBox::currentIndexChanged, &dialog, [&] {
        const auto kind = Kind(type->currentIndex());
        if (kind == Kind::Expression)
            first->setText(u"="_s);
        else if (kind == Kind::Text)
            first->clear();
        else
            first->setText(u"0"_s);
        refresh();
    });
    refresh();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        rule.range = Range::parse(area->text().trimmed());
        rule.kind = Kind(type->currentIndex());
        rule.stopIfTrue = stop->isChecked() && rule.kind != Kind::ColorScale;
        rule.formula.clear();
        rule.text.clear();
        rule.first = 0;
        rule.second = 0;
        bool valid = rule.range.isValid();
        if (rule.kind == Kind::Expression) {
            rule.formula = first->text().trimmed();
            if (rule.formula.startsWith(u'='))
                rule.formula = rule.formula.sliced(1).trimmed();
            if (rule.formula.isEmpty() || (rule.formula != originalFormula && !canParseFormula(rule.formula))) {
                message->setText(uiText(u"公式无效或包含暂不支持的语法。"));
                return;
            }
        } else if (rule.kind == Kind::Text) {
            rule.text = first->text();
            valid &= !rule.text.isEmpty();
        } else if (rule.kind != Kind::Duplicate && rule.kind != Kind::ColorScale) {
            bool ok = false;
            rule.first = first->text().toDouble(&ok);
            valid &= ok && std::isfinite(rule.first);
            if (rule.kind == Kind::Between) {
                rule.second = second->text().toDouble(&ok);
                valid &= ok && std::isfinite(rule.second) && rule.first <= rule.second;
            }
        }
        if (!valid) {
            message->setText(uiText(u"请输入有效的范围和条件。"));
            return;
        }
        if (rule.kind == Kind::ColorScale || rule.fill != originalFill || rule.foreground != originalForeground)
            rule.originalDifferentialId = -1;
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted ? std::optional(std::move(rule)) : std::nullopt;
}

}

void SpreadsheetEditor::newCondition()
{
    manageConditionRules(true);
}

void SpreadsheetEditor::manageConditions()
{
    manageConditionRules(false);
}

void SpreadsheetEditor::manageConditionRules(bool create)
{
    if (m_book.protectedDocument || !finishEditing(true))
        return;
    const auto areas = m_view->selectedRanges();
    if (areas.isEmpty())
        return;
    auto rules = sheet().conditionalFormats;
    const auto apply = [&] {
        if (rules != sheet().conditionalFormats) {
            auto next = m_book;
            next.sheets[next.active].conditionalFormats = std::move(rules);
            pushWorkbook(uiText(u"管理规则…"), std::move(next));
        }
    };
    if (create) {
        if (auto rule = editCondition(this, ConditionalFormat{.range = areas.first()})) {
            rules.prepend(std::move(*rule));
            apply();
        }
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"条件格式规则管理器"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *scope = new QComboBox(&dialog);
    scope->setObjectName(u"conditionalScope"_s);
    scope->addItems({uiText(u"当前选区"), uiText(u"当前工作表")});
    layout->addWidget(scope);
    auto *list = new QListWidget(&dialog);
    list->setObjectName(u"conditionalRules"_s);
    layout->addWidget(list);
    auto *actions = new QHBoxLayout;
    layout->addLayout(actions);
    auto *add = new QPushButton(uiText(u"新建规则…"), &dialog);
    auto *edit = new QPushButton(uiText(u"编辑规则…"), &dialog);
    auto *up = new QPushButton(uiText(u"上移"), &dialog);
    auto *down = new QPushButton(uiText(u"下移"), &dialog);
    auto *remove = new QPushButton(uiText(u"删除"), &dialog);
    for (auto *button : {add, edit, up, down, remove})
        actions->addWidget(button);
    const auto active = [&] {
        const auto *item = list->currentItem();
        return item ? item->data(Qt::UserRole).toInt() : -1;
    };
    const auto updateActions = [&] {
        const auto row = active();
        edit->setEnabled(row >= 0);
        remove->setEnabled(row >= 0);
        up->setEnabled(scope->currentIndex() == 1 && row > 0);
        down->setEnabled(scope->currentIndex() == 1 && row >= 0 && row + 1 < rules.size());
    };
    const auto refresh = [&](int row) {
        list->clear();
        QListWidgetItem *selected = nullptr;
        for (int i = 0; i < rules.size(); ++i) {
            const auto &rule = rules.at(i);
            if (scope->currentIndex() == 0 && !std::ranges::any_of(areas, [&](Range area) { return rule.range.intersects(area); }))
                continue;
            auto *item = new QListWidgetItem(u"%1. %2   %3"_s.arg(i + 1).arg(describeRule(rule), rule.range.name()), list);
            item->setData(Qt::UserRole, i);
            if (rule.stopIfTrue)
                item->setToolTip(uiText(u"如果为真则停止"));
            if (i == row)
                selected = item;
        }
        list->setCurrentItem(selected ? selected : list->item(0));
        updateActions();
    };
    connect(scope, &QComboBox::currentIndexChanged, &dialog, [&] { refresh(active()); });
    connect(list, &QListWidget::currentRowChanged, &dialog, updateActions);
    connect(up, &QPushButton::clicked, &dialog, [&] {
        const auto row = active();
        rules.swapItemsAt(row, row - 1);
        refresh(row - 1);
    });
    connect(down, &QPushButton::clicked, &dialog, [&] {
        const auto row = active();
        rules.swapItemsAt(row, row + 1);
        refresh(row + 1);
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        const auto row = active();
        rules.removeAt(row);
        refresh(row);
    });
    connect(add, &QPushButton::clicked, &dialog, [&] {
        if (auto rule = editCondition(&dialog, ConditionalFormat{.range = areas.first()})) {
            rules.prepend(std::move(*rule));
            refresh(0);
        }
    });
    connect(edit, &QPushButton::clicked, &dialog, [&] {
        const auto row = active();
        if (auto rule = editCondition(&dialog, rules.at(row))) {
            rules[row] = std::move(*rule);
            refresh(row);
        }
    });
    connect(list, &QListWidget::itemDoubleClicked, edit, &QPushButton::click);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh(0);
    dialog.resize(620, 390);
    if (dialog.exec() == QDialog::Accepted)
        apply();
}

}
