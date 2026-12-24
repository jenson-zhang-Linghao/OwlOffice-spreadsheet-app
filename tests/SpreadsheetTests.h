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
    void saveCsvInOriginalFormat();
    void importLegacyXls();
    void cancelWorkbookOpen();
    void filterLargeValueList();
    void conditionalRuleManagerRoundTrip();
    void typedFiltersRoundTrip();
    void validationMessagesRoundTrip();
    void saveValidatesPendingInput();
    void preserveUnsavedChangesOnFailedSave();
    void directionalFillAndFilteredRows();
    void batchInputAndValidation();
    void copyVisibleCellsWithFormulas();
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
    void expandedDataTools();
    void chartFileRoundTrip();
    void chartAndPrintSettingsRoundTrip();
    void pageSetupAndPreviewCommands();
    void viewRibbonCommands();
    void formulaRibbonCommands();
    void definedNamesRoundTrip();
    void homeRibbonMenus();
    void borderRibbonMenu();
    void spreadsheetContextMenus();
    void quickFileToolsAndRecentWorkbooks();
    void saveOpenedWorkbook();
    void draftStoreIsolation();
    void draftRecoveryLifecycle();
    void preserveXlsxCellValues();
    void namedStylesRoundTrip();
    void sheetTabLabels();
    void bilingualInterface();
};
