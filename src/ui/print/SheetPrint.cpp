#include "ui/print/SheetPrint.h"
#include "editor/ChartPainter.h"
#include "model/HomeFormats.h"
#include "model/NumberFormat.h"
#include "ui/UiLanguage.h"

#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrintPreviewWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QSignalBlocker>
#include <utility>

#include <algorithm>
#include <cmath>
#include <numeric>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr qreal PixelsPerInch = 96;
constexpr qreal PointsToPixels = PixelsPerInch / 72;
constexpr int MaximumPages = 200;
constexpr int MaximumCells = 500'000;
constexpr int HeadingWidth = 44;
constexpr int HeadingHeight = 24;

bool flag(const QMap<QString, QString> &map, const QString &name)
{
    const auto value = map.value(name);
    return value == u"1" || value == u"true";
}

int setting(const QMap<QString, QString> &map, const QString &name, int fallback, int minimum, int maximum)
{
    bool valid = false;
    const int number = map.value(name).toInt(&valid);
    return valid ? qBound(minimum, number, maximum) : fallback;
}

struct PrintAxis
{
    const QMap<int, int> &sizes;
    const QSet<int> &hidden;
    int defaultSize;

    int size(int at) const { return qMax(1, sizes.value(at, defaultSize)); }

    qreal offset(int at) const
    {
        qreal position = qreal(defaultSize) * at;
        for (auto it = sizes.cbegin(); it != sizes.cend() && it.key() < at; ++it)
            position += qMax(1, it.value()) - defaultSize;
        for (const auto i : hidden) {
            if (i < at)
                position -= size(i);
        }
        return position;
    }

    int lastForObject(int anchor, int edge, int limit) const
    {
        const qreal end = offset(anchor) + edge;
        int first = anchor;
        int last = limit - 1;
        while (first < last) {
            const int middle = first + (last - first) / 2;
            if (offset(middle + 1) < end)
                first = middle + 1;
            else
                last = middle;
        }
        return first;
    }

    QList<PrintSection> sections(int first, int last) const
    {
        QList<PrintSection> items;
        auto screen = offset(first);
        auto dimension = sizes.lowerBound(first);
        for (int i = first; i <= last; ++i) {
            const int width = dimension != sizes.cend() && dimension.key() == i ? qMax(1, (dimension++).value()) : defaultSize;
            if (hidden.contains(i))
                continue;
            items.append({i, screen, width});
            screen += width;
        }
        return items;
    }
};

qreal extent(const QList<PrintSection> &band)
{
    return std::accumulate(band.cbegin(), band.cend(), 0.0, [](qreal total, const PrintSection &section) {
        return total + section.size;
    });
}

QList<PrintSection> titles(const QList<SheetPrintTitle> &titles, const PrintAxis &sections, bool rows)
{
    QList<PrintSection> result;
    for (const auto &title : titles) {
        if (title.rows == rows && title.range.isValid())
            result.append(sections.sections(rows ? title.range.first.row : title.range.first.column,
                                            rows ? title.range.last.row : title.range.last.column));
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) { return a.index < b.index; });
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

QList<PrintSection> body(QList<PrintSection> sections, const QList<PrintSection> &titles)
{
    if (titles.isEmpty())
        return sections;
    QSet<int> excluded;
    for (const auto &item : titles)
        excluded.insert(item.index);
    sections.removeIf([&](const auto &item) { return excluded.contains(item.index); });
    return sections;
}

QList<QList<PrintSection>> split(const QList<PrintSection> &sections, qreal capacity, QList<int> breaks)
{
    std::sort(breaks.begin(), breaks.end());
    QList<QList<PrintSection>> result;
    QList<PrintSection> band;
    qreal used = 0;
    auto cut = breaks.cbegin();
    for (const auto &item : sections) {
        bool manual = false;
        while (cut != breaks.cend() && *cut <= item.index) {
            manual = true;
            ++cut;
        }
        if (!band.isEmpty() && (manual || used + item.size > capacity + 0.001)) {
            result.append(std::exchange(band, {}));
            if (result.size() > MaximumPages)
                return result;
            used = 0;
        }
        band.append(item);
        used += item.size;
    }
    result.append(std::move(band));
    return result;
}

bool fits(const QList<PrintSection> &sections, qreal capacity, int pageLimit)
{
    if (pageLimit == 0)
        return true;
    if (capacity < 0)
        return false;
    int pages = 1;
    qreal used = 0;
    for (const auto &item : sections) {
        if (item.size > capacity + .001)
            return false;
        if (used + item.size > capacity + .001) {
            if (++pages > pageLimit)
                return false;
            used = 0;
        }
        used += item.size;
    }
    return true;
}

QList<int> cuts(const QList<SheetPrintBreak> &breaks)
{
    QList<int> result;
    for (const auto &entry : breaks) {
        if (entry.manual)
            result.append(entry.index);
    }
    return result;
}

QList<qreal> edges(const QList<PrintSection> &sections, qreal start)
{
    QList<qreal> result{start};
    for (const auto &section : sections)
        result.append(result.last() + section.size);
    return result;
}

void paintPrintCell(QPainter &painter, const Workbook &book, const FormulaResults &results,
                    Address address, QRectF rect, bool grid)
{
    const auto &sheet = book.sheets.at(book.active);
    const auto cell = sheet.cell(address);
    const auto &style = book.style(cell.style);
    if (style.background.isValid())
        painter.fillRect(rect, style.background);
    if (grid) {
        painter.setPen(QColor(u"#cccccc"_s));
        painter.drawRect(rect);
    }
    const auto border = [&](const Border &style, QPointF first, QPointF last) {
        if (style.line.isEmpty() || style.line == u"none")
            return;
        const QColor color = style.color.isValid() ? style.color : QColor(Qt::black);
        const auto width = style.line == u"thick" ? 2.6 : style.line.startsWith(u"medium") ? 1.7 : 0.9;
        painter.setPen(QPen(color, width, style.line.contains(u"dash", Qt::CaseInsensitive) ? Qt::DashLine
                                           : style.line == u"dotted" ? Qt::DotLine : Qt::SolidLine));
        painter.drawLine(first, last);
    };
    border(style.top, rect.topLeft(), rect.topRight());
    border(style.right, rect.topRight(), rect.bottomRight());
    border(style.bottom, rect.bottomLeft(), rect.bottomRight());
    border(style.left, rect.topLeft(), rect.bottomLeft());
    if (style.diagonalUp)
        border(style.diagonal, rect.bottomLeft(), rect.topRight());
    if (style.diagonalDown)
        border(style.diagonal, rect.topLeft(), rect.bottomRight());
    const auto value = calculatedValue(cell, results, book.active, address);
    if (value.type == Value::Blank)
        return;
    const auto text = displayValue(value, style, book.date1904);
    QFont font(style.family.isEmpty() ? u"Arial"_s : style.family);
    font.setPixelSize(qMax(1, qRound(style.pointSize * PointsToPixels)));
    font.setBold(style.bold);
    font.setItalic(style.italic);
    font.setUnderline(style.underline || style.doubleUnderline);
    font.setStrikeOut(style.strike);
    painter.setFont(font);
    painter.setPen(style.foreground.isValid() ? style.foreground : QColor(Qt::black));
    const auto horizontal = style.horizontal ? style.horizontal : value.type == Value::Number ? Qt::AlignRight : Qt::AlignLeft;
    painter.save();
    painter.setClipRect(rect, Qt::IntersectClip);
    painter.drawText(rect.adjusted(3 + style.indent * 5, 1, -3, -1),
                     horizontal | style.vertical | (style.wrap ? Qt::TextWordWrap : 0), text);
    painter.restore();
}

void paintBand(QPainter &painter, const Workbook &book, const FormulaResults &results,
               const QList<PrintSection> &rows, const QList<PrintSection> &columns, QPointF topLeft,
               bool grid, const QList<std::pair<QRectF, QImage>> &pictures,
               const QList<std::pair<QRectF, int>> &charts, QHash<int, ChartData> &data)
{
    if (rows.isEmpty() || columns.isEmpty())
        return;
    const auto &sheet = book.sheets.at(book.active);
    const auto x = edges(columns, topLeft.x());
    const auto y = edges(rows, topLeft.y());
    const auto rect = [&](int row, int column, int lastRow, int lastColumn) {
        return QRectF(QPointF(x.at(column), y.at(row)), QPointF(x.at(lastColumn + 1), y.at(lastRow + 1)));
    };
    const auto lower = [](const QList<PrintSection> &sections, int value) {
        return std::lower_bound(sections.cbegin(), sections.cend(), value,
                                [](const auto &item, int i) { return item.index < i; }) - sections.cbegin();
    };
    QSet<CellKey> merged;
    for (const auto &range : sheet.merges()) {
        const int r = int(lower(rows, range.first.row));
        const int c = int(lower(columns, range.first.column));
        const int lastRow = int(lower(rows, range.last.row + 1)) - 1;
        const int lastColumn = int(lower(columns, range.last.column + 1)) - 1;
        if (r > lastRow || c > lastColumn)
            continue;
        for (int i = r; i <= lastRow; ++i) {
            for (int j = c; j <= lastColumn; ++j)
                merged.insert(Address{rows.at(i).index, columns.at(j).index}.key());
        }
        paintPrintCell(painter, book, results, range.first, rect(r, c, lastRow, lastColumn), grid);
    }
    for (int row = 0; row < rows.size(); ++row) {
        for (int column = 0; column < columns.size(); ++column) {
            const Address at{rows.at(row).index, columns.at(column).index};
            if (!merged.contains(at.key()))
                paintPrintCell(painter, book, results, at, rect(row, column, row, column), grid);
        }
    }
    if (pictures.isEmpty() && charts.isEmpty())
        return;
    const auto bounds = rect(0, 0, int(rows.size()) - 1, int(columns.size()) - 1);
    painter.save();
    painter.setClipRect(bounds, Qt::IntersectClip);
    const auto translation = topLeft - QPointF(columns.first().offset, rows.first().offset);
    for (const auto &[object, image] : pictures) {
        const auto area = object.translated(translation);
        if (area.intersects(bounds))
            painter.drawImage(area, image);
    }
    for (const auto &[object, index] : charts) {
        const auto area = object.translated(translation);
        if (!area.intersects(bounds))
            continue;
        const auto &chart = sheet.charts.at(index);
        auto found = data.constFind(index);
        if (found == data.cend())
            found = data.insert(index, resolveChartData(book, results, book.active, chart));
        paintChart(painter, area, chart, found.value());
    }
    painter.restore();
}

QSizeF printableSize(const QPageLayout &layout)
{
    return layout.paintRect(QPageLayout::Point).size() * PointsToPixels;
}

bool paintDocument(QPrinter &printer, const Workbook &book, const FormulaResults &results,
                   const SheetPrintPlan &plan, const QPageLayout &layout, const QSet<int> &filtered,
                   int first, int last)
{
    if (first > last || plan.pages.isEmpty())
        return false;
    printer.setFullPage(true);
    QPainter painter;
    if (!painter.begin(&printer))
        return false;
    const QRectF content = layout.paintRectPixels(printer.resolution());
    for (int index = first; index <= last; ++index) {
        if (index > first && !printer.newPage())
            return false;
        painter.save();
        painter.translate(content.topLeft());
        painter.scale(printer.resolution() / PixelsPerInch, printer.resolution() / PixelsPerInch);
        paintSheetPrintPage(painter, book, results, plan, index, printableSize(layout), filtered);
        painter.restore();
    }
    return painter.end();
}

}

QPageLayout sheetPageLayout(const SheetPrintSettings &settings)
{
    QPageSize::PageSizeId id = QPageSize::A4;
    switch (settings.setup.value(u"paperSize"_s).toInt()) {
    case 1: id = QPageSize::Letter; break;
    case 5: id = QPageSize::Legal; break;
    case 8: id = QPageSize::A3; break;
    case 11: id = QPageSize::A5; break;
    case 12: id = QPageSize::JisB4; break;
    case 13: id = QPageSize::JisB5; break;
    default: break;
    }
    const auto orientation = settings.setup.value(u"orientation"_s) == u"landscape"
        ? QPageLayout::Landscape : QPageLayout::Portrait;
    const auto margin = [&](const QString &name, qreal fallback) {
        bool valid = false;
        const auto number = settings.margins.value(name).toDouble(&valid);
        return valid && std::isfinite(number) && number >= 0 ? number : fallback;
    };
    const QPageSize paper(id);
    auto size = paper.size(QPageSize::Inch);
    if (orientation == QPageLayout::Landscape)
        size.transpose();
    const auto left = qMin(margin(u"left"_s, .7), size.width() - .1);
    const auto top = qMin(margin(u"top"_s, .75), size.height() - .1);
    const QMarginsF margins(left, top, qMin(margin(u"right"_s, .7), size.width() - left - .1),
                           qMin(margin(u"bottom"_s, .75), size.height() - top - .1));
    return QPageLayout(paper, orientation, margins, QPageLayout::Inch);
}

SheetPrintPlan paginateSheetPrint(const Sheet &sheet, const QSet<int> &filtered, QSizeF printable, Range selection)
{
    SheetPrintPlan plan;
    const auto &settings = sheet.print;
    const auto hidden = sheet.hiddenRows | filtered;
    const PrintAxis y{sheet.rowHeights, hidden, sheet.defaultRowHeight};
    const PrintAxis x{sheet.columnWidths, sheet.hiddenColumns, sheet.defaultColumnWidth};
    auto areas = selection.isValid() ? QList<Range>{selection} : settings.areas;
    auto used = sheet.usedRange();
    if (areas.isEmpty() || std::ranges::any_of(areas, [](Range range) {
        return (range.first.row == 0 && range.last.row == MaxRows - 1)
            || (range.first.column == 0 && range.last.column == MaxColumns - 1);
    })) {
        const auto include = [&](Address anchor, QPoint offset, QSize size) {
            if (!anchor.isValid() || hidden.contains(anchor.row) || sheet.hiddenColumns.contains(anchor.column))
                return;
            const Address last{y.lastForObject(anchor.row, offset.y() + size.height(), MaxRows),
                               x.lastForObject(anchor.column, offset.x() + size.width(), MaxColumns)};
            if (!used.isValid())
                used = {anchor, last};
            else {
                used.first.row = qMin(used.first.row, anchor.row);
                used.first.column = qMin(used.first.column, anchor.column);
                used.last.row = qMax(used.last.row, last.row);
                used.last.column = qMax(used.last.column, last.column);
            }
        };
        for (const auto &chart : sheet.charts)
            include(chart.anchor, chart.offset, chart.size);
        for (const auto &picture : sheet.pictures)
            include(picture.anchor, picture.offset, picture.size);
    }
    if (areas.isEmpty())
        areas.append(used);
    for (auto &range : areas) {
        if (range.first.row == 0 && range.last.row == MaxRows - 1)
            range.last.row = used.last.row;
        if (range.first.column == 0 && range.last.column == MaxColumns - 1)
            range.last.column = used.last.column;
    }
    plan.titleRows = titles(settings.titles, y, true);
    plan.titleColumns = titles(settings.titles, x, false);
    struct Area { QList<PrintSection> rows; QList<PrintSection> columns; };
    QList<Area> sections;
    qint64 cellCount = 0;
    for (const auto &area : areas) {
        if (!area.isValid())
            continue;
        auto rows = y.sections(area.first.row, area.last.row);
        auto columns = x.sections(area.first.column, area.last.column);
        if (rows.isEmpty() || columns.isEmpty())
            continue;
        rows = body(std::move(rows), plan.titleRows);
        columns = body(std::move(columns), plan.titleColumns);
        cellCount += (rows.size() + plan.titleRows.size()) * (columns.size() + plan.titleColumns.size());
        if (cellCount > MaximumCells) {
            plan.tooLarge = true;
            return plan;
        }
        sections.append({std::move(rows), std::move(columns)});
    }
    const bool headings = flag(settings.options, u"headings"_s);
    const auto prefixX = extent(plan.titleColumns) + (headings ? HeadingWidth : 0);
    const auto prefixY = extent(plan.titleRows) + (headings ? HeadingHeight : 0);
    const bool fitMode = flag(settings.pageProperties, u"fitToPage"_s);
    const int width = fitMode ? setting(settings.setup, u"fitToWidth"_s, 1, 0, 32767) : 0;
    const int height = fitMode ? setting(settings.setup, u"fitToHeight"_s, 1, 0, 32767) : 0;
    plan.scale = qreal(setting(settings.setup, u"scale"_s, 100, 10, 400)) / 100;
    if (fitMode && (width || height)) {
        qreal lower = 0, upper = 1;
        for (int i = 0; i < 28; ++i) {
            const auto trial = (lower + upper) / 2;
            if (std::ranges::all_of(sections, [&](const Area &area) {
                return fits(area.columns, printable.width() / trial - prefixX, width)
                    && fits(area.rows, printable.height() / trial - prefixY, height);
            }))
                lower = trial;
            else
                upper = trial;
        }
        plan.scale = upper == 1 ? 1 : qMax(lower, .000001);
    }
    const bool horizontalFirst = settings.setup.value(u"pageOrder"_s) == u"overThenDown";
    for (const auto &area : sections) {
        const auto rows = split(area.rows, printable.height() / plan.scale - prefixY,
                                fitMode ? QList<int>{} : cuts(settings.rowBreaks));
        const auto cols = split(area.columns, printable.width() / plan.scale - prefixX,
                                fitMode ? QList<int>{} : cuts(settings.columnBreaks));
        const auto add = [&](int row, int col) { plan.pages.append({rows.at(row), cols.at(col)}); };
        if (plan.pages.size() + rows.size() * cols.size() > MaximumPages) {
            plan.pages.clear();
            plan.tooLarge = true;
            return plan;
        }
        if (horizontalFirst) {
            for (int row = 0; row < rows.size(); ++row)
                for (int col = 0; col < cols.size(); ++col)
                    add(row, col);
        } else {
            for (int col = 0; col < cols.size(); ++col)
                for (int row = 0; row < rows.size(); ++row)
                    add(row, col);
        }
    }
    return plan;
}

void paintSheetPrintPage(QPainter &painter, const Workbook &book, const FormulaResults &results,
                         const SheetPrintPlan &plan, int page, QSizeF printable, const QSet<int> &filtered)
{
    const auto &sheet = book.sheets.at(book.active);
    const auto &settings = sheet.print;
    const auto &body = plan.pages.at(page);
    painter.save();
    painter.setClipRect(QRectF(QPointF{}, printable), Qt::IntersectClip);
    painter.scale(plan.scale, plan.scale);
    const bool headings = flag(settings.options, u"headings"_s);
    const bool grid = flag(settings.options, u"gridLines"_s);
    const auto headingWidth = headings ? HeadingWidth : 0;
    const auto headingHeight = headings ? HeadingHeight : 0;
    const auto titleWidth = extent(plan.titleColumns);
    const auto titleHeight = extent(plan.titleRows);
    const auto width = titleWidth + extent(body.columns) + headingWidth;
    const auto height = titleHeight + extent(body.rows) + headingHeight;
    const qreal dx = flag(settings.options, u"horizontalCentered"_s) ? qMax(0.0, (printable.width() / plan.scale - width) / 2) : 0;
    const qreal dy = flag(settings.options, u"verticalCentered"_s) ? qMax(0.0, (printable.height() / plan.scale - height) / 2) : 0;
    painter.translate(dx, dy);
    if (headings) {
        QFont font(u"Arial"_s);
        font.setPixelSize(11);
        painter.setFont(font);
        painter.setPen(QColor(u"#555555"_s));
        auto top = qreal(headingHeight);
        for (const auto *rows : {&plan.titleRows, &body.rows}) {
            for (const auto &row : *rows) {
                painter.drawText(QRectF(0, top, headingWidth, row.size), Qt::AlignCenter, QString::number(row.index + 1));
                top += row.size;
            }
        }
        auto left = qreal(headingWidth);
        for (const auto *columns : {&plan.titleColumns, &body.columns}) {
            for (const auto &column : *columns) {
                painter.drawText(QRectF(left, 0, column.size, headingHeight), Qt::AlignCenter, columnName(column.index));
                left += column.size;
            }
        }
    }
    const auto hidden = sheet.hiddenRows | filtered;
    const PrintAxis y{sheet.rowHeights, hidden, sheet.defaultRowHeight};
    const PrintAxis x{sheet.columnWidths, sheet.hiddenColumns, sheet.defaultColumnWidth};
    const auto object = [&](Address at, QPoint offset, QSize size) {
        return QRectF(QPointF(x.offset(at.column), y.offset(at.row)) + offset, QSizeF(size));
    };
    QList<std::pair<QRectF, QImage>> pictures;
    for (const auto &image : sheet.pictures) {
        if (!sheet.hiddenColumns.contains(image.anchor.column) && !hidden.contains(image.anchor.row))
            pictures.append({object(image.anchor, image.offset, image.size), image.image});
    }
    QList<std::pair<QRectF, int>> charts;
    for (int i = 0; i < sheet.charts.size(); ++i) {
        const auto &chart = sheet.charts.at(i);
        if (!sheet.hiddenColumns.contains(chart.anchor.column) && !hidden.contains(chart.anchor.row))
            charts.append({object(chart.anchor, chart.offset, chart.size), i});
    }
    QHash<int, ChartData> data;
    const QPointF start(headingWidth, headingHeight);
    paintBand(painter, book, results, plan.titleRows, plan.titleColumns, start, grid, pictures, charts, data);
    paintBand(painter, book, results, plan.titleRows, body.columns, start + QPointF(titleWidth, 0), grid, pictures, charts, data);
    paintBand(painter, book, results, body.rows, plan.titleColumns, start + QPointF(0, titleHeight), grid, pictures, charts, data);
    paintBand(painter, book, results, body.rows, body.columns, start + QPointF(titleWidth, titleHeight), grid, pictures, charts, data);
    painter.restore();
}

void previewSheetPrint(const Workbook &book, const FormulaResults &results, Range selection, QWidget *parent)
{
    const auto &sheet = book.sheets.at(book.active);
    const auto hidden = filteredRows(sheet, results, book.active, {}, book.date1904);
    const auto layout = sheetPageLayout(sheet.print);
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageLayout(layout);
    printer.setDocName(sheet.name);
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText(u"打印预览 · %1").arg(sheet.name));
    dialog.resize(960, 760);
    auto *body = new QVBoxLayout(&dialog);
    auto *controls = new QHBoxLayout;
    body->addLayout(controls);
    auto *scope = new QComboBox(&dialog);
    scope->setObjectName(u"printPreviewScope"_s);
    scope->addItem(sheet.print.areas.isEmpty() ? uiText(u"当前工作表") : uiText(u"已设打印区域"));
    if (selection.isValid())
        scope->addItem(uiText(u"当前选区"));
    controls->addWidget(scope);
    auto *previous = new QPushButton(uiText(u"上一页"), &dialog);
    auto *next = new QPushButton(uiText(u"下一页"), &dialog);
    auto *number = new QSpinBox(&dialog);
    number->setObjectName(u"printPreviewPage"_s);
    number->setMinimum(1);
    auto *total = new QLabel(&dialog);
    auto *zoom = new QComboBox(&dialog);
    zoom->addItems({uiText(u"适应页面"), u"100%"_s, u"150%"_s, u"200%"_s});
    auto *print = new QPushButton(uiText(u"打印…"), &dialog);
    controls->addWidget(previous);
    controls->addWidget(number);
    controls->addWidget(total);
    controls->addWidget(next);
    controls->addStretch();
    controls->addWidget(zoom);
    controls->addWidget(print);
    auto *preview = new QPrintPreviewWidget(&printer, &dialog);
    preview->setObjectName(u"sheetPrintPreview"_s);
    preview->setViewMode(QPrintPreviewWidget::SinglePageView);
    body->addWidget(preview, 1);
    auto *status = new QLabel(&dialog);
    status->setAlignment(Qt::AlignCenter);
    body->addWidget(status, 1);
    SheetPrintPlan plan;
    const auto sync = [&] {
        const QSignalBlocker stop(number);
        number->setValue(qMax(1, preview->currentPage()));
        previous->setEnabled(number->isEnabled() && number->value() > 1);
        next->setEnabled(number->isEnabled() && number->value() < number->maximum());
    };
    const auto refresh = [&] {
        plan = paginateSheetPrint(sheet, hidden, printableSize(layout), scope->currentIndex() == 1 ? selection : Range{});
        const int pages = int(plan.pages.size());
        preview->setVisible(pages > 0);
        status->setVisible(pages == 0);
        if (!pages)
            status->setText(plan.tooLarge ? uiText(u"打印范围过大。请缩小范围或调整缩放，预览最多支持 200 页。")
                                          : uiText(u"该范围没有可打印的可见单元格。"));
        print->setEnabled(pages > 0);
        number->setEnabled(pages > 0);
        number->setMaximum(qMax(1, pages));
        total->setText(u"/ %1"_s.arg(pages));
        if (pages > 0) {
            preview->updatePreview();
            preview->setCurrentPage(1);
        }
        sync();
    };
    QObject::connect(preview, &QPrintPreviewWidget::paintRequested, &dialog, [&](QPrinter *device) {
        paintDocument(*device, book, results, plan, layout, hidden, 0, int(plan.pages.size()) - 1);
    });
    QObject::connect(preview, &QPrintPreviewWidget::previewChanged, &dialog, sync);
    QObject::connect(number, &QSpinBox::valueChanged, preview, &QPrintPreviewWidget::setCurrentPage);
    QObject::connect(previous, &QPushButton::clicked, number, &QSpinBox::stepDown);
    QObject::connect(next, &QPushButton::clicked, number, &QSpinBox::stepUp);
    QObject::connect(scope, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(zoom, &QComboBox::currentIndexChanged, &dialog, [=](int index) {
        if (index == 0)
            preview->fitInView();
        else
            preview->setZoomFactor(.5 + .5 * index);
    });
    QObject::connect(print, &QPushButton::clicked, &dialog, [&] {
        QPrintDialog options(&printer, &dialog);
        const int lastPage = int(plan.pages.size());
        options.setMinMax(1, lastPage);
        options.setOption(QAbstractPrintDialog::PrintPageRange);
        if (options.exec() != QDialog::Accepted)
            return;
        const int first = printer.fromPage() > 0 ? printer.fromPage() - 1 : 0;
        const int last = printer.toPage() > 0 ? qMin(lastPage, printer.toPage()) - 1 : lastPage - 1;
        printer.setPageLayout(layout);
        paintDocument(printer, book, results, plan, layout, hidden, first, last);
    });
    refresh();
    dialog.exec();
}

}
