#pragma once

#include "formula/FormulaEngine.h"

#include <QPageLayout>

class QPainter;
class QWidget;

namespace hump {

struct PrintSection
{
    int index;
    qreal offset;
    int size;
    bool operator==(const PrintSection &) const = default;
};

struct SheetPrintPage
{
    QList<PrintSection> rows;
    QList<PrintSection> columns;
    bool operator==(const SheetPrintPage &) const = default;
};

struct SheetPrintPlan
{
    QList<PrintSection> titleRows;
    QList<PrintSection> titleColumns;
    QList<SheetPrintPage> pages;
    qreal scale = 1;
    bool tooLarge = false;
};

QPageLayout sheetPageLayout(const SheetPrintSettings &settings);
SheetPrintPlan paginateSheetPrint(const Sheet &sheet, const QSet<int> &filtered, QSizeF printable, Range selection = {});
void paintSheetPrintPage(QPainter &painter, const Workbook &book, const FormulaResults &results,
                         const SheetPrintPlan &plan, int page, QSizeF printable, const QSet<int> &filtered);
void previewSheetPrint(const Workbook &book, const FormulaResults &results, Range selection, QWidget *parent);

}
