#pragma once

#include <QObject>

class SpreadsheetTests final : public QObject
{
    Q_OBJECT

private slots:
    void formulas();
    void formulaLibrary();
    void workbookLinksRoundTrip();
    void workbookLinkCommands();
    void references();
    void workbookModel();
    void sheetModel();
    void typedCellInput();
    void delimitedText();
    void roundTrip();
    void sharedFormulaAndCompatibility();
    void nativeEditAndHistory();
    void inlineEditorPaint();
    void selectionOutlineRepaint();
    void singleCellSelectionPaint();
    void selectionGestures();
    void selectionPointerAlignment();
    void fillHandleAndFormulaCaret();
    void formulaEditingAssistance();
    void sharedCellBorders();
    void homeFileRoundTrip();
    void homeRibbonCommands();
    void insertRibbonCommands();
    void dataRibbonCommands();
    void chartFileRoundTrip();
    void viewRibbonCommands();
    void formulaRibbonCommands();
    void homeRibbonMenus();
    void borderRibbonMenu();
    void spreadsheetContextMenus();
    void quickFileToolsAndRecentWorkbooks();
    void saveOpenedWorkbook();
    void namedStylesRoundTrip();
    void sheetTabLabels();
    void bilingualInterface();
};
