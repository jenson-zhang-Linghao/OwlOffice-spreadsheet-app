#include "ui/print/SheetPrint.h"
#include "ui/UiLanguage.h"
#include "model/NumberFormat.h"

#include <QFont>
#include <QPrinter>
#include <QPrintPreviewDialog>
#include <QTextDocument>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

QString cellContent(const Value &value, const CellStyle &style, bool date1904)
{
    auto content = displayValue(value, style, date1904).toHtmlEscaped();
    content.replace(u'\n', u"<br>"_s);
    if (style.bold) content = u"<b>"_s + content + u"</b>"_s;
    if (style.italic) content = u"<i>"_s + content + u"</i>"_s;
    if (style.underline) content = u"<u>"_s + content + u"</u>"_s;
    if (style.strike) content = u"<s>"_s + content + u"</s>"_s;
    return content.isEmpty() ? u"&nbsp;"_s : content;
}

QString printTable(const Workbook &book, const FormulaResults &results, const Range range)
{
    const auto &sheet = book.sheets.at(book.active);
    QString table = u"<table width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"_s;
    QHash<CellKey, Range> merged;
    for (const auto &merge : sheet.merges()) {
        if (!merge.intersects(range))
            continue;
        const Range clipped{{qMax(range.first.row, merge.first.row), qMax(range.first.column, merge.first.column)},
                            {qMin(range.last.row, merge.last.row), qMin(range.last.column, merge.last.column)}};
        for (int r = clipped.first.row; r <= clipped.last.row; ++r) {
            if (sheet.hiddenRows.contains(r))
                continue;
            for (int c = clipped.first.column; c <= clipped.last.column; ++c) {
                if (!sheet.hiddenColumns.contains(c))
                    merged.insert(Address{r, c}.key(), merge);
            }
        }
    }
    QSet<CellKey> printed;
    for (int row = range.first.row; row <= range.last.row; ++row) {
        if (sheet.hiddenRows.contains(row))
            continue;
        table += u"<tr>"_s;
        for (int column = range.first.column; column <= range.last.column; ++column) {
            if (sheet.hiddenColumns.contains(column))
                continue;
            const Address address{row, column};
            const auto it = merged.constFind(address.key());
            auto origin = address;
            int rows = 1;
            int columns = 1;
            if (it != merged.cend()) {
                origin = it->first;
                if (printed.contains(origin.key()))
                    continue;
                printed.insert(origin.key());
                for (int r = row + 1; r <= qMin(it->last.row, range.last.row); ++r)
                    rows += !sheet.hiddenRows.contains(r);
                for (int c = column + 1; c <= qMin(it->last.column, range.last.column); ++c)
                    columns += !sheet.hiddenColumns.contains(c);
            }
            const auto cell = sheet.cell(origin);
            const auto &style = book.style(cell.style);
            const auto value = calculatedValue(cell, results, book.active, origin);
            const QString align = style.horizontal == Qt::AlignHCenter ? u"center"_s
                : style.horizontal == Qt::AlignRight || (!style.horizontal && value.type == Value::Number)
                    ? u"right"_s : u"left"_s;
            table += u"<td align=\"%1\" rowspan=\"%2\" colspan=\"%3\" style=\"font-size:%4pt;"_s
                         .arg(align).arg(rows).arg(columns).arg(style.pointSize);
            if (sheet.gridLines)
                table += u"border:1px solid #dddddd;"_s;
            if (style.background.isValid())
                table += u"background-color:%1;"_s.arg(style.background.name());
            if (style.foreground.isValid())
                table += u"color:%1;"_s.arg(style.foreground.name());
            table += u"\">"_s + cellContent(value, style, book.date1904) + u"</td>"_s;
        }
        table += u"</tr>"_s;
    }
    return table + u"</table>"_s;
}

}

bool previewSheetPrint(const Workbook &book, const FormulaResults &results, Range selection, QWidget *parent)
{
    const auto &sheet = book.sheets.at(book.active);
    const auto range = selection.size() > 1 ? selection : sheet.usedRange();
    if (!range.isValid() || range.size() > 30'000 || range.last.column - range.first.column >= 40)
        return false;
    QTextDocument document;
    document.setDefaultFont(QFont(u"Arial"_s, 10));
    document.setMetaInformation(QTextDocument::DocumentTitle, sheet.name);
    document.setHtml(printTable(book, results, range));
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(sheet.name);
    QPrintPreviewDialog dialog(&printer, parent);
    dialog.setWindowTitle(uiText(u"打印预览 · %1").arg(sheet.name));
    QObject::connect(&dialog, &QPrintPreviewDialog::paintRequested, &document, [&document](QPrinter *device) {
        document.print(device);
    });
    dialog.resize(940, 720);
    dialog.exec();
    return true;
}

}
