# OwlOffice Spreadsheet — Native Spreadsheet Editor for macOS

English · [简体中文](README.zh-CN.md)

OwlOffice Spreadsheet is an open-source desktop spreadsheet editor built with C++20 and Qt 6 Widgets. Open and edit Excel workbooks and CSV files, calculate formulas, and create charts locally. The app supports English and Simplified Chinese, with macOS as its primary tested platform.

[Download](#download) · [Features](#features) · [Quick start](#quick-start) · [How it works](#how-it-works) · [Build from source](#build-from-source) · [MIT License](#license)

## Download

Download the latest DMG, open it, and drag the app to Applications. Version 0.1.1 and later support macOS 15.0 or later on Apple Silicon and Intel Macs. The DMG includes the Qt runtime. [Latest GitHub release](https://github.com/jenson-zhang-Linghao/OwlOffice-spreadsheet-app/releases/latest)

![OwlOffice Spreadsheet in English. The Data ribbon sits above a worksheet with monthly sales figures and a linked line chart.](docs/screenshots/data-en.png)

## Features

| Area | What you can do |
| --- | --- |
| Excel and CSV files | Create, open, edit, and save XLSX workbooks. Edit and save CSV files in their original format. Import Excel 97–2003 XLS workbooks and save edits as XLSX. |
| Editing and formatting | Edit cells directly or in the formula bar. Use undo and redo, paste special, fill series, font and number formats, borders, wrapping, and merged cells. |
| Formulas and auditing | Use functions such as `SUM`, `IFERROR`, `INDEX`, `VLOOKUP`, and `PMT`. Get function and argument hints, highlight cell references, trace precedents and dependents, and locate formula errors across the workbook. Create and manage workbook- and worksheet-scoped named ranges. |
| Workbook links | Link cells or ranges in another local XLSX workbook. Refresh links, change the source, or convert links to their current values. |
| Data tools | Sort by multiple columns, filter by values or text, number and date conditions, copy visible results, split text into columns, preview duplicate removal, and trim spaces. |
| Rules | Create or edit conditional formatting rules for the selection or worksheet. Set a comparison, formula, or color scale, adjust priority, and stop evaluation after a matching rule. Configure validation with input messages and error alerts. |
| Charts and notes | Create column, bar, line, area, pie, doughnut, scatter, or radar charts. Edit series, axes, and data labels. Combine columns and lines with a secondary axis. Add floating pictures and edit cell notes. |
| View and print | Freeze panes, switch worksheet headings or gridlines, zoom from 10% to 400%, fit a selection, and preview paginated output with saved print areas, repeating titles, and page breaks. |

See [workbook editing](docs/screenshots/workbook.png) and [formula auditing](docs/screenshots/formulas.png) in the Simplified Chinese interface.

## Quick start

1. Open an XLSX, XLS, or CSV file from **File → Open**. **File → Recent Files** reopens a previous workbook.
2. Enter a cell or range address, such as `A1:C20`, in the name box. Enter a formula such as `=SUM(B2:B12)` in the formula bar and press Enter.
3. Select a range with headers and choose **Data → Chart** to create a chart. To audit a formula, select its cell and choose **Formulas → Trace Precedents**.
4. Save changes with **File → Save**. CSV saves back to the original file. Imported XLS workbooks prompt for a new XLSX file. Use **Save As** to turn a CSV into an XLSX workbook.
5. The status bar shows **Unsaved changes** while a workbook has pending edits. Creating, opening, or closing a workbook prompts you to save or discard changes. If validation rejects the current input during saving, correct the input and save again.

### Draft recovery

OwlOffice saves a local draft after edits, including text still being entered in a cell or the formula bar. It keeps separate drafts for different workbooks, even when their filenames match, and for new workbooks without a filename.

After an unexpected exit, choose **Restore Draft** or **Discard Draft** when prompted. **File → Recover Drafts** lists drafts you set aside and drafts whose original files are unavailable. A restored workbook is marked as unsaved. Save it as a new XLSX copy to keep the original file intact. Successfully saving or explicitly discarding a workbook clears its active draft.

### Charts and printing

- Select a chart and choose **Edit Chart → Edit Data Series** to add, remove, or reorder series. Use cell references for the series name, categories or X values, and series values. A column chart can combine columns and line series, with a secondary value axis for selected lines.
- **Axis Settings** controls titles, visibility, direction, gridlines, and numeric bounds. **Data Labels** controls which values or names appear, where they appear, and whether settings apply to all series or one series. Pie and doughnut charts can show percentages.
- Use **File → Page Setup** to enter one or more print areas, repeat rows or columns on each page, set paper and margins, and specify manual breaks. Use **Print Preview** to switch between the saved print areas and the current selection, navigate pages, and print. Fit-to-pages mode calculates its own page breaks. Preview supports up to 200 pages.
- XLSX saves supported chart settings and print layout with the worksheet.

### Named ranges and formula auditing

- Use **Formulas → New Name** to name a selected range. Choose **Workbook** to share it across the workbook, or choose a worksheet to give it local scope.
- Use **Formulas → Name Manager** to edit or delete a name or jump to its range. In formulas, a local name takes precedence over a same-named workbook definition. Use `='Sales 2026'!Revenue` from another sheet. Type a name in the Name Box to select its range.
- **Trace Precedents** and **Trace Dependents** include references through names. **Error Checking** lists formula errors and cells using saved results, with a link to each cell. Both scopes and their references are saved in XLSX.

### Data and formatting rules

- **Home → Conditional Formatting → Manage Rules** switches between the selection and the worksheet. In worksheet scope, moving a rule up increases its priority. Formula references are relative to the upper-left cell of the applied range, as in `=$B2>100`.
- In a column’s filter menu, open **Custom Filter** and choose **Number Filters** or **Date Filters**. Numeric ranges include both endpoints. Enter `2026`, `2026-03`, or `2026-03-15` to match an entire year, month, or day, including times within it. Existing Gregorian year, month, and day groups can be reopened from XLSX.
- **Data → Data Validation** configures the condition, the message displayed when a cell is selected, and the alert shown after invalid input. Stop blocks the edit, while Warning and Information let you confirm it.

XLSX retains supported conditional formatting rules, filters, and validation settings. CSV stores values only.

### Opening large workbooks

XLSX, XLS, and CSV files are read in the background. If opening takes longer than a moment, the dialog shows the current stage and a percentage for measurable stages. Select **Cancel Open** or press **Esc** to keep your current workbook and selection. Formula results computed while loading XLSX filters are reused when the sheet opens.

Opening a column filter uses a searchable list with up to 200,000 distinct values. Searching or toggling the matching checkboxes preserves choices outside the search results. Applying a filter updates row visibility without rebuilding the workbook.

### Editing shortcuts

| Action | Shortcut and behavior |
| --- | --- |
| Fill Down / Fill Right | **Ctrl+D / Ctrl+R** (**⌘D / ⌘R** on macOS). The selected top row or left column supplies the source. If the selection is one row or column deep, use the preceding row or column. |
| Enter in Selection | Type a value or formula in the grid or formula bar, then press **Ctrl+Enter** (**⌘Enter** on macOS). Relative references move from the active cell. You can also use **Home → Fill → Enter in Selection**. |
| Copy Visible Cells Only | Copying with an active filter omits filtered-out rows and manually hidden rows and columns. Use **Edit → Copy Visible Cells Only** to omit hidden cells without a filter. |

Fill Down, Fill Right, and Enter in Selection leave filtered-out rows untouched. Each successful operation can be undone in one step. A failed validation blocks the entire edit.

On first launch, OwlOffice Spreadsheet follows the preferred system language. Choose **Language → English** or **Language → 简体中文**, then restart the app to apply the choice. macOS system dialogs follow the system language.

## How it works

1. **Read and model.** libarchive unpacks the Office Open XML parts in an XLSX file. The native XLS reader loads BIFF8 records from OLE storage, and the CSV reader decodes delimited text. The `Workbook` model links worksheets, shared styles, charts, and external workbook references. A `Sheet` stores populated cells by address.
2. **Edit and calculate.** The editor applies commands through Qt's `QUndoStack`. The formula engine parses expressions, evaluates references recursively, caches results for the current calculation pass, and detects circular references.
3. **Render.** The Qt grid displays calculated values, cell styles, and conditional formatting. The chart renderer reads its series from the bound cell ranges and refreshes when those values change.
4. **Save.** The writer serializes supported workbook features as XLSX parts and commits the archive using `QSaveFile`. It keeps imported Excel named styles and themes, and appends newly edited formats to the style table.

## Build from source

Requires CMake 3.21 or later, a C++20 compiler, Qt 6.10 or later with Widgets, Xml, and PrintSupport, and libarchive. Regression tests also require Qt Test. On macOS the build can use the SDK copy of libarchive.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$(brew --prefix qtbase)" -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
open build/OwlOfficeSpreadsheet.app
```

To open a workbook from the terminal, pass its path to `build/OwlOfficeSpreadsheet.app/Contents/MacOS/OwlOfficeSpreadsheet`.

## File compatibility

Edits to existing plain XLSX cell values can be saved in place while retaining the original styles, charts, and workbook parts. The app refreshes affected numeric formula caches it can reliably compute and requests recalculation when Excel opens the file in automatic calculation mode. Changes that require rebuilding the workbook use the regular save path. If rebuilding would omit features such as advanced charts, filters, or styles, the app lists the affected items before offering a compatibility copy. Protected workbooks open in read-only mode, and encrypted workbooks are rejected.

- **CSV** preserves the input encoding, delimiter, and record line endings when saving. UTF-8 and BOM-marked Unicode are supported. Builds with iconv also support GB18030 input and output. Unchanged fields keep their text, including leading-zero identifiers. CSV stores one sheet's values, including calculated formula results. Save as XLSX to retain formulas, formatting, and multiple sheets.
- **XLS** imports unencrypted Excel 97–2003 (BIFF8) workbooks for editing. It reads worksheet data, common formulas and styles, merged cells, notes, and common validation rules. Legacy charts, macros, and some other features are reported before conversion. Undecodable formulas keep their stored values when available. Saving writes a separate XLSX file and preserves the XLS original.

Unsupported formulas keep their original text and any saved result. That cached result can become stale after dependent cells change. Remote link refresh, external defined names, and three-dimensional references are currently unsupported.

## Source layout

| Directory | Responsibility |
| --- | --- |
| [`src/model`](src/model) | Workbook data, cells, styles, and chart bindings |
| [`src/formula`](src/formula) | Formula evaluation, references, and function assistance |
| [`src/io`](src/io) | XLSX and CSV input and output, ZIP, and BIFF8 XLS import |
| [`src/editor`](src/editor) | Qt grid, cell editing, charts, and undo commands |
| [`src/ui`](src/ui) | Menus, ribbon, dialogs, print preview, and interface text |
| [`tests`](tests) | Workbook round trips, formulas, and native UI regression tests |

## License

OwlOffice Spreadsheet is distributed under the [MIT License](LICENSE). The ribbon artwork has a [separate copyright notice](resources/ribbon/LICENSE). Qt and libarchive retain their own licenses.
