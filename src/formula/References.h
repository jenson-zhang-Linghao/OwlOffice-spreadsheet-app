#pragma once

#include "model/Workbook.h"

#include <functional>

namespace hump {

struct FormulaReference
{
    Address address;
    QString sheet;
    bool absoluteRow = false;
    bool absoluteColumn = false;
    bool qualified = false;
    QString workbook;
    QString directory;
    int linkIndex() const;
};

struct FormulaReferenceSpan
{
    qsizetype start;
    qsizetype end;
    FormulaReference first;
    std::optional<FormulaReference> last;
};

struct FormulaNameReference
{
    QString name;
    QString sheet;
    qsizetype length;
};

std::optional<FormulaNameReference> formulaNameAt(const QString &formula, qsizetype offset);
QString rewriteFormulaNames(const QString &formula,
                            const std::function<QString(const FormulaNameReference &, QStringView)> &rewrite);
QString absoluteFormulaRange(QStringView sheet, Range range);

struct SheetReference
{
    int sheet;
    Range range;
    bool operator==(const SheetReference &) const = default;
};

std::optional<SheetReference> resolvedFormulaRange(const Workbook &book, int sheet, const QString &formula);

struct ExternalReference
{
    int link;
    QString sheet;
    Range range;
};

std::optional<FormulaReference> parseReference(QStringView token);
std::optional<FormulaReferenceSpan> referenceAt(const QString &formula, qsizetype cursor);
QString lockFormulaReference(const QString &text, const FormulaReferenceSpan &span);
qsizetype referenceLength(const QString &expression, qsizetype offset);
QString shiftFormula(const QString &formula, int rows, int columns);
QStringList formulaReferences(const QString &formula);
QList<SheetReference> resolvedFormulaReferences(const Workbook &book, int sheet, const QString &formula);
QList<ExternalReference> externalFormulaReferences(const QString &formula);
QString rewriteExternalReferences(const QString &formula, const std::function<QString(const FormulaReference &)> &qualifier);
QString externalQualifier(QString workbook, const QString &sheet, const QString &directory = {});
QString displayWorkbookFormula(const Workbook &book, const QString &formula);
QString expandWorkbookAreas(const QString &formula);
QString renameFormulaSheet(const QString &formula, const QString &oldName, const QString &newName);
QString changeFormulaAxis(const QString &formula, const QString &formulaSheet,
                          const QString &changedSheet, bool rows, int index, int delta);

}
