#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/ChartPainter.h"
#include "editor/SheetView.h"
#include "model/HomeFormats.h"
#include "formula/References.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

class ChartPreview final : public QWidget
{
public:
    explicit ChartPreview(QWidget *parent) : QWidget(parent)
    {
        setAccessibleName(uiText(u"图表预览"));
        setMinimumSize(415, 270);
    }

    void setChart(SheetChart chart, ChartData data)
    {
        m_chart = std::move(chart);
        m_data = std::move(data);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        QSize scaled = m_chart.size;
        scaled.scale(size(), Qt::KeepAspectRatio);
        paintChart(painter, QRect(QPoint((width() - scaled.width()) / 2, (height() - scaled.height()) / 2), scaled),
                   m_chart, m_data);
    }

private:
    SheetChart m_chart;
    ChartData m_data;
};

QString referenceText(const ChartReference &reference)
{
    if (!reference.range.isValid())
        return {};
    if (reference.sheet.isEmpty())
        return reference.range.name();
    return absoluteFormulaRange(reference.sheet, reference.range);
}

bool editSeries(QWidget *parent, const Workbook &book, SheetChart &draft)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText(u"编辑数据系列"));
    dialog.resize(815, 335);
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(0, 5, &dialog);
    table->setObjectName(u"chartSeriesTable"_s);
    table->setHorizontalHeaderLabels({uiText(u"系列名称"), uiText(u"名称单元格"), uiText(u"分类或 X 值"),
                                      uiText(u"系列数值"), uiText(u"绘图方式")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setColumnHidden(4, draft.kind != ChartKind::Column);
    layout->addWidget(table);
    auto *actions = new QHBoxLayout;
    auto *add = new QPushButton(uiText(u"添加系列"), &dialog);
    auto *remove = new QPushButton(uiText(u"删除系列"), &dialog);
    auto *up = new QPushButton(uiText(u"上移"), &dialog);
    auto *down = new QPushButton(uiText(u"下移"), &dialog);
    for (auto *button : {add, remove, up, down})
        actions->addWidget(button);
    actions->addStretch();
    layout->addLayout(actions);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    auto bindings = chartBindings(draft);
    if (circularChart(draft.kind) && bindings.size() > 1)
        bindings.resize(1);
    const auto update = [&] {
        const int row = table->currentRow();
        add->setEnabled(table->rowCount() < (circularChart(draft.kind) ? 1 : MaxChartSeries));
        remove->setEnabled(row >= 0);
        up->setEnabled(row > 0);
        down->setEnabled(row >= 0 && row + 1 < table->rowCount());
    };
    const auto insert = [&](int row, const ChartBinding &binding) {
        table->insertRow(row);
        const QStringList values{binding.name, referenceText(binding.title), referenceText(binding.categories),
                                 referenceText(binding.values)};
        for (int column = 0; column < values.size(); ++column)
            table->setItem(row, column, new QTableWidgetItem(values.at(column)));
        auto *plot = new QComboBox(table);
        plot->addItems({uiText(u"柱形图"), uiText(u"折线图"), uiText(u"折线图（次坐标轴）")});
        plot->setCurrentIndex(binding.secondary ? 2 : binding.line ? 1 : 0);
        table->setCellWidget(row, 4, plot);
    };
    for (const auto &binding : std::as_const(bindings))
        insert(table->rowCount(), binding);
    QObject::connect(table, &QTableWidget::currentCellChanged, &dialog, update);
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        bindings.append(ChartBinding{});
        insert(table->rowCount(), bindings.last());
        table->setCurrentCell(table->rowCount() - 1, 3);
        table->editItem(table->currentItem());
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        const int row = table->currentRow();
        bindings.removeAt(row);
        table->removeRow(row);
        update();
    });
    const auto move = [&](int offset) {
        const int row = table->currentRow();
        const int to = row + offset;
        for (int col = 0; col < 4; ++col) {
            auto *first = table->takeItem(row, col);
            table->setItem(row, col, table->takeItem(to, col));
            table->setItem(to, col, first);
        }
        auto *fromPlot = qobject_cast<QComboBox *>(table->cellWidget(row, 4));
        auto *toPlot = qobject_cast<QComboBox *>(table->cellWidget(to, 4));
        const int fromIndex = fromPlot->currentIndex();
        fromPlot->setCurrentIndex(toPlot->currentIndex());
        toPlot->setCurrentIndex(fromIndex);
        bindings.move(row, to);
        table->setCurrentCell(to, 0);
    };
    QObject::connect(up, &QPushButton::clicked, &dialog, [&] { move(-1); });
    QObject::connect(down, &QPushButton::clicked, &dialog, [&] { move(1); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        auto next = bindings;
        bool hasColumn = false;
        for (int row = 0; row < next.size(); ++row) {
            auto &binding = next[row];
            binding.name = table->item(row, 0)->text().trimmed().left(255);
            const auto read = [&](int column, ChartReference &ref, bool required) {
                const auto text = table->item(row, column)->text().trimmed();
                if (text.isEmpty()) {
                    ref = {};
                    return !required;
                }
                ref = parseChartReference(text);
                return ref.range.isValid() && ref.range.size() <= MaxChartCells
                    && (ref.sheet.isEmpty() || book.sheetIndex(ref.sheet) >= 0)
                    && (column == 1 ? ref.range.size() == 1
                                    : ref.range.first.row == ref.range.last.row || ref.range.first.column == ref.range.last.column);
            };
            if (!read(1, binding.title, false) || !read(2, binding.categories, false)
                || !read(3, binding.values, binding.valueCache.isEmpty())
                || (binding.categories.range.isValid() && binding.values.range.isValid()
                    && binding.categories.range.size() != binding.values.range.size())) {
                table->selectRow(row);
                status->setText(uiText(u"第 %1 个系列的引用无效。名称需引用单格，数值和分类需引用等长的单行或单列。").arg(row + 1));
                return;
            }
            if (binding.categories != bindings.at(row).categories)
                binding.categoryCache.clear();
            if (binding.values.range.isValid() && binding.values != bindings.at(row).values)
                binding.valueCache.clear();
            const auto *plot = qobject_cast<QComboBox *>(table->cellWidget(row, 4));
            binding.line = draft.kind == ChartKind::Column && plot->currentIndex() != 0;
            binding.secondary = binding.line && plot->currentIndex() == 2;
            hasColumn |= !binding.line;
        }
        if (next.isEmpty() || (draft.kind == ChartKind::Column && !hasColumn)) {
            status->setText(uiText(next.isEmpty() ? u"至少保留一个数据系列。" : u"组合图至少需要一个柱形系列。"));
            return;
        }
        draft.source = {};
        draft.bindings = std::move(next);
        dialog.accept();
    });
    if (table->rowCount())
        table->setCurrentCell(0, 0);
    update();
    return dialog.exec() == QDialog::Accepted;
}

bool editAxes(QWidget *parent, SheetChart &draft)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText(u"坐标轴设置"));
    dialog.setMinimumWidth(385);
    auto *layout = new QVBoxLayout(&dialog);
    auto *tabs = new QTabWidget(&dialog);
    layout->addWidget(tabs);
    struct AxisFields { QLineEdit *title, *min, *max; QCheckBox *visible, *reverse, *grid; };
    const auto addAxis = [&](const ChartAxis &axis, QString name, bool numeric) {
        auto *page = new QWidget(tabs);
        auto *form = new QFormLayout(page);
        auto *title = new QLineEdit(axis.title, page);
        title->setMaxLength(255);
        auto bound = [&](std::optional<double> number) {
            auto *field = new QLineEdit(number ? QString::number(*number, 'g', 16) : QString{}, page);
            field->setPlaceholderText(uiText(u"自动"));
            return field;
        };
        auto *minimum = numeric ? bound(axis.minimum) : nullptr;
        auto *maximum = numeric ? bound(axis.maximum) : nullptr;
        auto *visible = new QCheckBox(uiText(u"显示坐标轴"), page);
        auto *reverse = new QCheckBox(uiText(u"反向排列"), page);
        auto *grid = new QCheckBox(uiText(u"显示主要网格线"), page);
        visible->setChecked(axis.visible);
        reverse->setChecked(axis.reversed);
        grid->setChecked(axis.gridLines);
        form->addRow(uiText(u"标题"), title);
        if (numeric) {
            form->addRow(uiText(u"最小值"), minimum);
            form->addRow(uiText(u"最大值"), maximum);
        }
        form->addRow(visible);
        form->addRow(reverse);
        form->addRow(grid);
        tabs->addTab(page, name);
        return AxisFields{title, minimum, maximum, visible, reverse, grid};
    };
    const bool xy = draft.kind == ChartKind::Scatter;
    const auto category = addAxis(draft.categoryAxis, uiText(xy ? u"X 轴" : u"分类轴"), xy);
    const auto value = addAxis(draft.valueAxis, uiText(xy ? u"Y 轴" : u"数值轴"), true);
    const bool second = draft.kind == ChartKind::Column
        && std::ranges::any_of(draft.bindings, [](const ChartBinding &binding) { return binding.secondary; });
    const auto secondary = second ? addAxis(draft.secondaryAxis, uiText(u"次坐标轴"), true) : AxisFields{};
    auto *status = new QLabel(&dialog);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const auto read = [](const AxisFields &fields, ChartAxis &axis) {
            if (!fields.title)
                return true;
            axis = {fields.title->text().trimmed(), {}, {}, fields.visible->isChecked(),
                    fields.reverse->isChecked(), fields.grid->isChecked()};
            const auto number = [](QLineEdit *field, std::optional<double> &result) {
                if (!field || field->text().trimmed().isEmpty())
                    return true;
                bool ok = false;
                result = field->text().trimmed().toDouble(&ok);
                return ok && std::isfinite(*result);
            };
            return number(fields.min, axis.minimum) && number(fields.max, axis.maximum)
                && (!axis.minimum || !axis.maximum || *axis.minimum < *axis.maximum);
        };
        auto next = draft;
        if (!read(category, next.categoryAxis) || !read(value, next.valueAxis) || !read(secondary, next.secondaryAxis)) {
            status->setText(uiText(u"请输入有效的轴范围，最小值须小于最大值。"));
            return;
        }
        draft = std::move(next);
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted;
}

bool editLabels(QWidget *parent, const ChartData &data, SheetChart &draft)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText(u"数据标签"));
    auto *layout = new QFormLayout(&dialog);
    auto *target = new QComboBox(&dialog);
    target->addItem(uiText(u"全部系列"));
    const auto available = chartBindings(draft);
    for (int index = 0; index < available.size() && (!circularChart(draft.kind) || index == 0); ++index) {
        const auto found = std::ranges::find(data, available.at(index), &ChartSeriesData::binding);
        target->addItem(found == data.end() ? uiText(u"系列 %1").arg(index + 1) : found->name);
    }
    layout->addRow(uiText(u"系列"), target);
    auto *position = new QComboBox(&dialog);
    using Position = ChartLabelPosition;
    const std::pair<Position, QStringView> positions[] = {
        {Position::Automatic, u"自动"}, {Position::Center, u"居中"}, {Position::InsideBase, u"轴内侧"},
        {Position::InsideEnd, u"数据点内侧"}, {Position::OutsideEnd, u"数据点外侧"}, {Position::Above, u"上方"},
        {Position::Below, u"下方"}, {Position::Left, u"左侧"}, {Position::Right, u"右侧"}, {Position::BestFit, u"最佳匹配"}
    };
    layout->addRow(uiText(u"标签位置"), position);
    auto *inherit = new QCheckBox(uiText(u"使用全部系列的设置"), &dialog);
    auto *value = new QCheckBox(uiText(u"值"), &dialog);
    auto *category = new QCheckBox(uiText(u"分类名称"), &dialog);
    auto *series = new QCheckBox(uiText(u"系列名称"), &dialog);
    auto *percent = new QCheckBox(uiText(u"百分比"), &dialog);
    for (auto *control : {inherit, value, category, series, percent})
        layout->addRow(control);
    percent->setVisible(circularChart(draft.kind));
    auto bindings = chartBindings(draft);
    auto defaults = draft.labels;
    const auto sync = [&] {
        const int index = target->currentIndex() - 1;
        const auto labels = index < 0 ? std::optional(defaults) : bindings.at(index).labels;
        const auto state = labels.value_or(defaults);
        const QSignalBlocker stop(inherit);
        const QSignalBlocker stopPosition(position);
        inherit->setEnabled(index >= 0);
        inherit->setChecked(!labels);
        value->setChecked(state.value);
        category->setChecked(state.category);
        series->setChecked(state.series);
        percent->setChecked(state.percent);
        const bool mixed = draft.kind == ChartKind::Column && std::ranges::any_of(bindings, &ChartBinding::line);
        const auto kind = index >= 0 && draft.kind == ChartKind::Column && bindings.at(index).line
            ? ChartKind::Line : draft.kind;
        const auto offers = [&](Position id) {
            if (id == Position::Automatic || id == Position::Center || id == state.position)
                return true;
            if (index < 0 && mixed)
                return false;
            if (circularChart(kind))
                return id == Position::InsideEnd || id == Position::OutsideEnd || id == Position::BestFit;
            if (kind == ChartKind::Column || kind == ChartKind::Bar)
                return id == Position::InsideBase || id == Position::InsideEnd || id == Position::OutsideEnd;
            return kind != ChartKind::Area
                && (id == Position::Above || id == Position::Below || id == Position::Left || id == Position::Right);
        };
        position->clear();
        for (const auto &[id, text] : positions) {
            if (offers(id))
                position->addItem(uiText(text), int(id));
        }
        position->setCurrentIndex(position->findData(int(state.position)));
        position->setEnabled(labels.has_value());
        for (auto *check : {value, category, series, percent})
            check->setEnabled(labels.has_value());
    };
    const auto save = [&] {
        const int index = target->currentIndex() - 1;
        const ChartLabels labels{value->isChecked(), category->isChecked(), series->isChecked(), percent->isChecked(),
                                 Position(position->currentData().toInt())};
        if (index < 0)
            defaults = labels;
        else
            bindings[index].labels = inherit->isChecked() ? std::nullopt : std::optional(labels);
    };
    QObject::connect(target, &QComboBox::currentIndexChanged, &dialog, sync);
    QObject::connect(inherit, &QCheckBox::clicked, &dialog, [&] { save(); sync(); });
    QObject::connect(position, &QComboBox::currentIndexChanged, &dialog, save);
    for (auto *check : {value, category, series, percent})
        QObject::connect(check, &QCheckBox::clicked, &dialog, save);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    sync();
    if (dialog.exec() != QDialog::Accepted)
        return false;
    draft.labels = defaults;
    if (!draft.bindings.isEmpty() || std::ranges::any_of(bindings, [](const ChartBinding &entry) { return entry.labels.has_value(); })) {
        draft.source = {};
        draft.bindings = std::move(bindings);
    }
    return true;
}

}

bool SpreadsheetEditor::hasSelectedChart() const
{
    const int index = m_view->selectedChart();
    return index >= 0 && index < sheet().charts.size();
}

void SpreadsheetEditor::insertChart(std::optional<ChartKind> kind)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    if (m_view->selectedRanges().size() != 1) {
        emit notice(uiText(u"请选中一块连续的数据区域。"));
        return;
    }
    SheetChart chart;
    chart.kind = kind.value_or(ChartKind::Column);
    chart.source = selection();
    if (chart.source.size() == 1)
        chart.source = currentRegion(sheet(), chart.source.first);
    guessChartSource(m_book, m_results, chart);
    if (!kind)
        chart.kind = recommendedChart(resolveChartData(m_book, m_results, m_book.active, chart));
    chart.title = chartKindName(chart.kind).toString();
    const auto selection = chart.source;
    const auto grid = m_view->viewport()->size();
    const auto zoom = sheet().zoom / 100.0;
    chart.anchor = m_view->currentAddress();
    if (selection.isValid()) {
        const auto cell = m_view->cellRectInViewport(selection.last);
        if (selection.last.column + 1 < MaxColumns && cell.right() >= 0 && cell.right() + 16 + chart.size.width() * zoom < grid.width())
            chart.anchor = {selection.first.row, selection.last.column + 1};
        else if (selection.last.row + 1 < MaxRows && cell.bottom() >= 0 && cell.bottom() + 16 + chart.size.height() * zoom < grid.height())
            chart.anchor = {selection.last.row + 1, selection.first.column};
    }
    const int cascade = int(sheet().charts.size() % 5) * 12;
    chart.offset = {12 + cascade, 10 + cascade};
    if (!configureChart(chart, false))
        return;
    auto next = m_book;
    auto &charts = next.sheets[next.active].charts;
    const auto index = int(charts.size());
    charts.append(std::move(chart));
    pushWorkbook(uiText(u"插入图表"), std::move(next));
    m_view->selectChart(index);
    focusGrid();
}

void SpreadsheetEditor::editChart()
{
    if (m_book.protectedDocument || !hasSelectedChart())
        return;
    finishEditing();
    const int index = m_view->selectedChart();
    auto chart = sheet().charts.at(index);
    if (!configureChart(chart, true) || chart == sheet().charts.at(index))
        return;
    auto next = m_book;
    next.sheets[next.active].charts[index] = std::move(chart);
    pushWorkbook(uiText(u"编辑图表"), std::move(next));
    m_view->selectChart(index);
    focusGrid();
}

void SpreadsheetEditor::deleteChart()
{
    if (m_book.protectedDocument || !hasSelectedChart())
        return;
    finishEditing();
    auto next = m_book;
    next.sheets[next.active].charts.removeAt(m_view->selectedChart());
    pushWorkbook(uiText(u"删除图表"), std::move(next));
    focusGrid();
}

bool SpreadsheetEditor::configureChart(SheetChart &chart, bool existing)
{
    QDialog dialog(this);
    dialog.setWindowTitle(existing ? uiText(u"编辑图表") : uiText(u"创建图表"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *body = new QHBoxLayout;
    layout->addLayout(body, 1);
    auto *fields = new QFormLayout;
    body->addLayout(fields);
    auto *kind = new QComboBox(&dialog);
    kind->setObjectName(u"chartType"_s);
    for (const auto type : ChartKinds)
        kind->addItem(chartKindName(type).toString(), int(type));
    kind->setCurrentIndex(kind->findData(int(chart.kind)));
    fields->addRow(uiText(u"图表类型"), kind);
    auto *title = new QLineEdit(chart.title, &dialog);
    title->setObjectName(u"chartTitle"_s);
    title->setMaxLength(255);
    title->setMinimumWidth(150);
    fields->addRow(uiText(u"标题"), title);
    auto *source = new QLineEdit(chart.source.isValid() ? chart.source.name() : QString{}, &dialog);
    source->setObjectName(u"chartSource"_s);
    source->setPlaceholderText(existing ? uiText(u"使用现有系列") : uiText(u"例如 A1:D8"));
    fields->addRow(uiText(u"数据区域"), source);
    auto *direction = new QComboBox(&dialog);
    direction->addItems({uiText(u"按列"), uiText(u"按行")});
    direction->setCurrentIndex(int(chart.seriesInRows));
    fields->addRow(uiText(u"数据系列"), direction);
    auto *headers = new QCheckBox(uiText(u"包含系列标题"), &dialog);
    headers->setChecked(chart.headers);
    fields->addRow(headers);
    auto *categories = new QCheckBox(uiText(u"包含分类标签或 X 值"), &dialog);
    categories->setChecked(chart.categories);
    fields->addRow(categories);
    auto *legend = new QCheckBox(uiText(u"显示图例"), &dialog);
    legend->setChecked(chart.legend);
    fields->addRow(legend);
    auto *anchor = new QLineEdit(chart.anchor.name(), &dialog);
    anchor->setObjectName(u"chartAnchor"_s);
    fields->addRow(uiText(u"左上角单元格"), anchor);
    auto *dimensions = new QHBoxLayout;
    auto *width = new QSpinBox(&dialog);
    auto *height = new QSpinBox(&dialog);
    width->setAccessibleName(uiText(u"图表宽度"));
    height->setAccessibleName(uiText(u"图表高度"));
    width->setRange(qMin(260, chart.size.width()), qMax(1600, chart.size.width()));
    height->setRange(qMin(180, chart.size.height()), qMax(1200, chart.size.height()));
    width->setValue(chart.size.width());
    height->setValue(chart.size.height());
    dimensions->addWidget(width);
    dimensions->addWidget(new QLabel(u"×"_s, &dialog));
    dimensions->addWidget(height);
    fields->addRow(uiText(u"宽度 × 高度"), dimensions);
    auto *settings = new QHBoxLayout;
    auto *seriesOptions = new QPushButton(uiText(u"编辑数据系列"), &dialog);
    auto *axisOptions = new QPushButton(uiText(u"坐标轴设置"), &dialog);
    auto *labelsOptions = new QPushButton(uiText(u"数据标签"), &dialog);
    for (auto *button : {seriesOptions, axisOptions, labelsOptions})
        settings->addWidget(button);
    fields->addRow(settings);
    auto *preview = new ChartPreview(&dialog);
    body->addWidget(preview, 1);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);

    auto options = chart;
    auto draft = chart;
    const auto refresh = [&] {
        draft = options;
        draft.kind = ChartKind(kind->currentData().toInt());
        draft.title = title->text().trimmed();
        draft.legend = legend->isChecked();
        draft.anchor = Address::parse(anchor->text().trimmed());
        if (draft.anchor != chart.anchor)
            draft.offset = {};
        draft.size = {width->value(), height->value()};
        const bool fromRange = !source->text().trimmed().isEmpty();
        for (auto *widget : {static_cast<QWidget *>(direction), static_cast<QWidget *>(headers), static_cast<QWidget *>(categories)})
            widget->setEnabled(fromRange);
        if (fromRange) {
            draft.source = Range::parse(source->text().trimmed());
            draft.seriesInRows = direction->currentIndex() == 1;
            draft.headers = headers->isChecked();
            draft.categories = categories->isChecked();
            draft.bindings.clear();
        } else {
            draft.source = {};
        }
        if (draft.kind != ChartKind::Column) {
            for (auto &entry : draft.bindings)
                entry.line = entry.secondary = false;
        }
        const auto data = resolveChartData(m_book, m_results, m_book.active, draft);
        axisOptions->setEnabled(!circularChart(draft.kind) && draft.kind != ChartKind::Radar);
        labelsOptions->setEnabled(!data.isEmpty());
        QString message;
        if (!draft.anchor.isValid())
            message = uiText(u"请输入有效的图表位置，例如 E2。");
        else if ((fromRange && !chartSourceValid(draft)) || (!fromRange && draft.bindings.isEmpty()))
            message = uiText(u"请选择有效的数据区域，并保留至少一个系列和一个数据点。");
        else if (circularChart(draft.kind) && draft.bindings.size() > 1)
            message = uiText(u"请在编辑数据系列中为饼图或圆环图保留一个系列。");
        else if (!existing && !plottableChartData(data, draft.kind))
            message = circularChart(draft.kind) ? uiText(u"饼图和圆环图至少需要一个大于零的数值。") : uiText(u"请选择包含数值的数据区域。");
        status->setText(message);
        status->setVisible(!message.isEmpty());
        buttons->button(QDialogButtonBox::Ok)->setEnabled(message.isEmpty());
        preview->setChart(draft, data);
    };
    connect(seriesOptions, &QPushButton::clicked, &dialog, [&] {
        if (editSeries(&dialog, m_book, draft)) {
            options.bindings = draft.bindings;
            source->clear();
            refresh();
        }
    });
    connect(axisOptions, &QPushButton::clicked, &dialog, [&] {
        if (editAxes(&dialog, draft)) {
            options.categoryAxis = draft.categoryAxis;
            options.valueAxis = draft.valueAxis;
            options.secondaryAxis = draft.secondaryAxis;
            refresh();
        }
    });
    connect(labelsOptions, &QPushButton::clicked, &dialog, [&] {
        if (editLabels(&dialog, resolveChartData(m_book, m_results, m_book.active, draft), draft)) {
            options.labels = draft.labels;
            options.bindings = draft.bindings;
            if (!draft.bindings.isEmpty())
                source->clear();
            refresh();
        }
    });
    connect(kind, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(direction, &QComboBox::currentIndexChanged, &dialog, refresh);
    for (auto *field : {title, source, anchor})
        connect(field, &QLineEdit::textChanged, &dialog, refresh);
    for (auto *check : {headers, categories, legend})
        connect(check, &QCheckBox::toggled, &dialog, refresh);
    for (auto *dimension : {width, height})
        connect(dimension, &QSpinBox::valueChanged, &dialog, refresh);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return false;
    chart = std::move(draft);
    return true;
}

}
