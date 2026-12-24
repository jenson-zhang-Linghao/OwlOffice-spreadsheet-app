#include "editor/SpreadsheetEditor.h"
#include "editor/SheetView.h"
#include "io/xlsx/XlsxPrintSettings.h"
#include "ui/UiLanguage.h"
#include "ui/print/SheetPrint.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

QString titleText(const SheetPrintSettings &settings, bool rows)
{
    for (const auto &title : settings.titles) {
        if (title.rows == rows) {
            return rows ? u"%1:%2"_s.arg(title.range.first.row + 1).arg(title.range.last.row + 1)
                        : columnName(title.range.first.column) + u':' + columnName(title.range.last.column);
        }
    }
    return {};
}

QString breakText(const QList<SheetPrintBreak> &breaks, bool rows)
{
    QStringList items;
    for (const auto &entry : breaks) {
        if (entry.manual)
            items.append(rows ? QString::number(entry.index + 1) : columnName(entry.index));
    }
    items.removeDuplicates();
    return items.join(u", "_s);
}

bool readBreaks(QString text, QList<SheetPrintBreak> &breaks, bool rows)
{
    text = text.trimmed().replace(u'，', u',');
    QSet<int> indexes;
    for (const auto &token : text.split(u',', Qt::SkipEmptyParts)) {
        const auto part = token.trimmed();
        const auto address = Address::parse(rows ? u'A' + part : part + u'1');
        const int index = rows ? address.row : address.column;
        if (index < 1)
            return false;
        indexes.insert(index);
    }
    if (indexes.size() > 1026)
        return false;
    breaks.removeIf([&](const SheetPrintBreak &entry) { return entry.manual && !indexes.contains(entry.index); });
    for (const auto index : indexes) {
        if (!std::ranges::any_of(breaks, [index](const auto &entry) { return entry.index == index && entry.manual; }))
            breaks.append({index, 0, rows ? MaxColumns - 1 : MaxRows - 1});
    }
    if (breaks.size() > 1026)
        return false;
    std::stable_sort(breaks.begin(), breaks.end(), [](const auto &a, const auto &b) { return a.index < b.index; });
    return true;
}

}

void SpreadsheetEditor::showPrintPreview()
{
    if (finishEditing(true))
        previewSheetPrint(m_book, m_results, selection(), this);
}

void SpreadsheetEditor::editPrintSetup()
{
    if (m_book.protectedDocument || !finishEditing(true))
        return;
    const auto original = sheet().print;
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"页面设置…"));
    dialog.setMinimumWidth(490);
    auto *body = new QVBoxLayout(&dialog);
    auto *tabs = new QTabWidget(&dialog);
    body->addWidget(tabs);
    auto *paperPage = new QWidget(tabs);
    auto *page = new QFormLayout(paperPage);
    tabs->addTab(paperPage, uiText(u"页面"));
    auto *rangePage = new QWidget(tabs);
    auto *ranges = new QFormLayout(rangePage);
    tabs->addTab(rangePage, uiText(u"打印区域"));

    auto *paper = new QComboBox(&dialog);
    const auto paperCode = original.setup.value(u"paperSize"_s, u"9"_s).toInt();
    const std::pair<QStringView, int> sizes[]{{u"A3", 8}, {u"A4", 9}, {u"A5", 11}, {u"B4", 12},
                                             {u"B5 (JIS)", 13}, {u"Letter", 1}, {u"Legal", 5}};
    for (const auto &[label, code] : sizes)
        paper->addItem(label.toString(), code);
    if (paper->findData(paperCode) < 0)
        paper->addItem(uiText(u"文件中的纸张 (%1)").arg(paperCode), paperCode);
    paper->setCurrentIndex(paper->findData(paperCode));
    auto *orientation = new QComboBox(&dialog);
    orientation->addItem(uiText(u"纵向"), u"portrait"_s);
    orientation->addItem(uiText(u"横向"), u"landscape"_s);
    orientation->setCurrentIndex(int(original.setup.value(u"orientation"_s) == u"landscape"));
    auto *order = new QComboBox(&dialog);
    order->addItem(uiText(u"先向下再向右"), u"downThenOver"_s);
    order->addItem(uiText(u"先向右再向下"), u"overThenDown"_s);
    order->setCurrentIndex(int(original.setup.value(u"pageOrder"_s) == u"overThenDown"));
    auto *mode = new QComboBox(&dialog);
    mode->addItems({uiText(u"按百分比缩放"), uiText(u"按页数调整")});
    const auto isSet = [](const QMap<QString, QString> &map, const QString &key) {
        return map.value(key) == u"1" || map.value(key) == u"true";
    };
    const bool originalFit = isSet(original.pageProperties, u"fitToPage"_s);
    mode->setCurrentIndex(int(originalFit));
    auto *scale = new QSpinBox(&dialog);
    scale->setRange(10, 400);
    scale->setSuffix(u"%"_s);
    scale->setValue(original.setup.value(u"scale"_s, u"100"_s).toInt());
    const auto dimension = [&](const QString &key) {
        auto *box = new QSpinBox(&dialog);
        box->setRange(0, 32767);
        box->setSpecialValueText(uiText(u"自动"));
        box->setValue(original.setup.value(key, u"1"_s).toInt());
        return box;
    };
    auto *width = dimension(u"fitToWidth"_s);
    auto *height = dimension(u"fitToHeight"_s);
    page->addRow(uiText(u"纸张"), paper);
    page->addRow(uiText(u"方向"), orientation);
    page->addRow(uiText(u"缩放方式"), mode);
    page->addRow(uiText(u"缩放比例"), scale);
    page->addRow(uiText(u"宽度（页）"), width);
    page->addRow(uiText(u"高度（页）"), height);
    page->addRow(uiText(u"分页顺序"), order);
    auto *margins = new QWidget(tabs);
    auto *marginLayout = new QFormLayout(margins);
    tabs->addTab(margins, uiText(u"页边距"));
    const std::pair<QStringView, QStringView> sides[]{{u"top", u"上边距"}, {u"bottom", u"下边距"},
                                                      {u"left", u"左边距"}, {u"right", u"右边距"}};
    QList<QDoubleSpinBox *> marginFields;
    for (const auto &[key, label] : sides) {
        auto *field = new QDoubleSpinBox(&dialog);
        field->setRange(0, 1000);
        field->setDecimals(2);
        field->setSuffix(u" mm"_s);
        const auto fallback = key == u"top" || key == u"bottom" ? .75 : .7;
        field->setValue(original.margins.value(key.toString(), QString::number(fallback)).toDouble() * 25.4);
        marginLayout->addRow(uiText(label), field);
        marginFields.append(field);
    }
    const auto mapCheck = [&](QStringView text, const QString &key, QFormLayout *layout) {
        auto *control = new QCheckBox(uiText(text), &dialog);
        control->setChecked(isSet(original.options, key));
        layout->addRow(control);
        return control;
    };
    auto *centerX = mapCheck(u"水平居中", u"horizontalCentered"_s, marginLayout);
    auto *centerY = mapCheck(u"垂直居中", u"verticalCentered"_s, marginLayout);
    auto *grid = mapCheck(u"打印网格线", u"gridLines"_s, ranges);
    auto *headings = mapCheck(u"打印行列编号", u"headings"_s, ranges);
    QStringList texts;
    for (const auto &range : original.areas)
        texts.append(range.name());
    auto *areas = new QLineEdit(texts.join(u", "_s), &dialog);
    areas->setObjectName(u"printAreas"_s);
    areas->setPlaceholderText(u"A1:F25, H1:J20"_s);
    ranges->addRow(uiText(u"打印区域"), areas);
    auto *useSelection = new QPushButton(uiText(u"使用当前选区"), &dialog);
    const auto selected = m_view->selectedRanges();
    useSelection->setEnabled(!selected.isEmpty());
    ranges->addRow(QString{}, useSelection);
    auto *rows = new QLineEdit(titleText(original, true), &dialog);
    auto *columns = new QLineEdit(titleText(original, false), &dialog);
    rows->setObjectName(u"printRepeatRows"_s);
    columns->setObjectName(u"printRepeatColumns"_s);
    rows->setPlaceholderText(u"1:2"_s);
    columns->setPlaceholderText(u"A:B"_s);
    ranges->addRow(uiText(u"每页重复的行"), rows);
    ranges->addRow(uiText(u"每页重复的列"), columns);
    auto *rowBreaks = new QLineEdit(breakText(original.rowBreaks, true), &dialog);
    auto *columnBreaks = new QLineEdit(breakText(original.columnBreaks, false), &dialog);
    rowBreaks->setObjectName(u"printRowBreaks"_s);
    columnBreaks->setObjectName(u"printColumnBreaks"_s);
    rowBreaks->setPlaceholderText(u"15, 30"_s);
    columnBreaks->setPlaceholderText(u"C, F"_s);
    ranges->addRow(uiText(u"在这些行前分页"), rowBreaks);
    ranges->addRow(uiText(u"在这些列前分页"), columnBreaks);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    status->hide();
    body->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    body->addWidget(buttons);

    const auto updateMode = [&] {
        const bool fit = mode->currentIndex() == 1;
        scale->setEnabled(!fit);
        width->setEnabled(fit);
        height->setEnabled(fit);
        rowBreaks->setEnabled(!fit);
        columnBreaks->setEnabled(!fit);
    };
    connect(mode, &QComboBox::currentIndexChanged, &dialog, updateMode);
    connect(useSelection, &QPushButton::clicked, &dialog, [&] {
        QStringList addresses;
        for (const auto &range : selected)
            addresses.append(range.name());
        areas->setText(addresses.join(u", "_s));
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto initialOrientation = orientation->currentIndex();
    const auto initialOrder = order->currentIndex();
    const auto initialScale = scale->value();
    const auto initialWidth = width->value();
    const auto initialHeight = height->value();
    QList<double> initialMargins;
    for (auto *field : marginFields)
        initialMargins.append(field->value());
    auto settings = original;
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        settings = original;
        const auto area = areas->text().trimmed().replace(u'，', u',');
        const auto error = [&](QStringView message, QWidget *tab) {
            status->setText(uiText(message));
            status->show();
            tabs->setCurrentWidget(tab);
        };
        settings.areas.clear();
        if (!area.isEmpty() && !xlsx::readPrintRanges(area, sheet().name, false, settings)) {
            error(u"请输入有效的打印区域，多个区域用逗号分隔。", rangePage);
            return;
        }
        const auto repeat = [&](const QLineEdit *field, bool repeatRows) {
            auto text = field->text().trimmed();
            if (text == titleText(original, repeatRows))
                return true;
            settings.titles.removeIf([repeatRows](const SheetPrintTitle &entry) { return entry.rows == repeatRows; });
            if (text.isEmpty())
                return true;
            if (!text.contains(u':'))
                text += u':' + text;
            SheetPrintSettings parsed;
            if (!xlsx::readPrintRanges(text, sheet().name, true, parsed) || parsed.titles.size() != 1
                || parsed.titles.first().rows != repeatRows)
                return false;
            settings.titles.append(parsed.titles.first());
            return true;
        };
        if (!repeat(rows, true) || !repeat(columns, false)) {
            error(u"请输入有效的重复标题，例如行 1:2 或列 A:B。", rangePage);
            return;
        }
        if ((rowBreaks->text() != breakText(original.rowBreaks, true) && !readBreaks(rowBreaks->text(), settings.rowBreaks, true))
            || (columnBreaks->text() != breakText(original.columnBreaks, false)
                && !readBreaks(columnBreaks->text(), settings.columnBreaks, false))) {
            error(u"请输入有效的分页位置，多个位置用逗号分隔。", rangePage);
            return;
        }
        const bool fit = mode->currentIndex() == 1;
        if (fit && width->value() == 0 && height->value() == 0) {
            error(u"按页数调整时，至少指定一个方向的页数。", paperPage);
            return;
        }
        if (paper->currentData().toInt() != paperCode)
            settings.setup.insert(u"paperSize"_s, paper->currentData().toString());
        if (orientation->currentIndex() != initialOrientation)
            settings.setup.insert(u"orientation"_s, orientation->currentData().toString());
        if (order->currentIndex() != initialOrder)
            settings.setup.insert(u"pageOrder"_s, order->currentData().toString());
        if (fit != originalFit)
            settings.pageProperties.insert(u"fitToPage"_s, fit ? u"1"_s : u"0"_s);
        if (fit && (!originalFit || width->value() != initialWidth || height->value() != initialHeight)) {
            settings.setup.insert(u"fitToWidth"_s, QString::number(width->value()));
            settings.setup.insert(u"fitToHeight"_s, QString::number(height->value()));
        } else if (!fit && (originalFit || scale->value() != initialScale)) {
            settings.setup.insert(u"scale"_s, QString::number(scale->value()));
        }
        bool changedMargins = false;
        for (int i = 0; i < marginFields.size(); ++i) {
            if (marginFields.at(i)->value() != initialMargins.at(i)) {
                changedMargins = true;
                settings.margins.insert(sides[i].first.toString(), QString::number(marginFields.at(i)->value() / 25.4, 'g', 12));
            }
        }
        if (changedMargins || paper->currentData().toInt() != paperCode || orientation->currentIndex() != initialOrientation) {
            const auto full = sheetPageLayout(settings).fullRect(QPageLayout::Millimeter);
            if (marginFields.at(0)->value() + marginFields.at(1)->value() >= full.height()
                || marginFields.at(2)->value() + marginFields.at(3)->value() >= full.width()) {
                error(u"页边距必须小于纸张尺寸。", margins);
                return;
            }
        }
        const auto setCheck = [&](const QCheckBox *control, const QString &key) {
            if (control->isChecked() != isSet(original.options, key))
                settings.options.insert(key, control->isChecked() ? u"1"_s : u"0"_s);
        };
        setCheck(grid, u"gridLines"_s);
        setCheck(headings, u"headings"_s);
        setCheck(centerX, u"horizontalCentered"_s);
        setCheck(centerY, u"verticalCentered"_s);
        dialog.accept();
    });
    updateMode();
    if (dialog.exec() == QDialog::Accepted && settings != original) {
        auto next = m_book;
        next.sheets[next.active].print = std::move(settings);
        pushWorkbook(uiText(u"页面设置…"), std::move(next));
    }
}

}
