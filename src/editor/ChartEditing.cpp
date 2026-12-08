#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/ChartPainter.h"
#include "editor/SheetView.h"
#include "model/HomeFormats.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>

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
    auto *source = new QLineEdit(chart.source.name(), &dialog);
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
    auto *preview = new ChartPreview(&dialog);
    body->addWidget(preview, 1);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);

    auto draft = chart;
    const auto refresh = [&] {
        draft = chart;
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
        const auto data = resolveChartData(m_book, m_results, m_book.active, draft);
        QString message;
        if (!draft.anchor.isValid())
            message = uiText(u"请输入有效的图表位置，例如 E2。");
        else if (fromRange && !chartSourceValid(draft))
            message = uiText(u"请选择有效的数据区域，并保留至少一个系列和一个数据点。");
        else if (!existing && !plottableChartData(data, draft.kind))
            message = circularChart(draft.kind) ? uiText(u"饼图和圆环图至少需要一个大于零的数值。") : uiText(u"请选择包含数值的数据区域。");
        status->setText(message);
        status->setVisible(!message.isEmpty());
        buttons->button(QDialogButtonBox::Ok)->setEnabled(message.isEmpty());
        preview->setChart(draft, data);
    };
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
