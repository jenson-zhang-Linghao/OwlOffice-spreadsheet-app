# OwlOfficeSpreadsheet — Native Spreadsheet Editor for macOS

English · [简体中文](README.zh-CN.md)

OwlOfficeSpreadsheet is an open-source desktop spreadsheet editor built with C++20 and Qt 6 Widgets. Open and edit Excel XLSX workbooks, import CSV files, calculate formulas, and create charts locally. The app supports English and Simplified Chinese, with macOS as its primary tested platform.

[Download](#download) · [Features](#features) · [Quick start](#quick-start) · [How it works](#how-it-works) · [Build from source](#build-from-source) · [MIT License](#license)

## Download

Download the latest DMG, open it, and drag OwlOfficeSpreadsheet to Applications. Version 0.1.1 and later support macOS 15.0 or later on Apple Silicon and Intel Macs. The DMG includes the Qt runtime. [Latest GitHub release](https://github.com/jenson-zhang-Linghao/OwlOffice-spreadsheet-app/releases/latest)

![OwlOfficeSpreadsheet in English. The Data ribbon sits above a worksheet with monthly sales figures and a linked line chart.](docs/screenshots/data-en.png)

## Features

| Area | What you can do |
| --- | --- |
| Excel and CSV files | Create, open, edit, and save XLSX workbooks. Import UTF-8 or BOM-marked Unicode CSV files. Reopen recent files and manage sheets. |
| Editing and formatting | Edit cells directly or in the formula bar. Use undo and redo, paste special, fill series, font and number formats, borders, wrapping, and merged cells. |
| Formulas and auditing | Use functions such as `SUM`, `IFERROR`, `INDEX`, `VLOOKUP`, and `PMT`. Get function and argument hints, highlight cell references, and trace precedents and dependents. |
| Workbook links | Link cells or ranges in another local XLSX workbook. Refresh links, change the source, or convert links to their current values. |
| Data tools | Create formatted tables, apply conditional formatting, sort by two keys, filter by value, remove duplicate rows, and trim spaces. |
| Charts and notes | Create column, bar, line, area, pie, doughnut, scatter, or radar charts. The chart series follow their worksheet data. Add floating pictures and edit cell notes. |
| View and print | Freeze panes, switch worksheet headings or gridlines, zoom from 10% to 400%, fit a selection, and preview a print range. |

See [workbook editing](docs/screenshots/workbook.png) and [formula auditing](docs/screenshots/formulas.png) in the Simplified Chinese interface.

## Quick start

1. Open an XLSX workbook or CSV file from **File → Open**. **File → Recent Files** reopens a previous workbook.
2. Enter a cell or range address, such as `A1:C20`, in the name box. Enter a formula such as `=SUM(B2:B12)` in the formula bar and press Enter.
3. Select a range with headers and choose **Data → Chart** to create a chart. To audit a formula, select its cell and choose **Formulas → Trace Precedents**.
4. Save changes with **File → Save**. CSV imports can be saved as XLSX.

On first launch, OwlOfficeSpreadsheet follows the preferred system language. Choose **Language → English** or **Language → 简体中文**, then restart the app to apply the choice. macOS system dialogs follow the system language.

## How it works

1. **Read and model.** libarchive unpacks the Office Open XML parts in an XLSX file. The `Workbook` model links worksheets, shared styles, charts, and external workbook references. A `Sheet` stores populated cells by address.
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

Supported XLSX workbooks can be saved to their original paths. When the app detects features it cannot fully write back, such as some advanced charts, filters, or styles, it lists those items before offering a compatibility copy. Protected workbooks open in read-only mode. Encrypted workbooks and legacy binary XLS files are currently unsupported.

Unsupported formulas keep their original text and any saved result. That cached result can become stale after dependent cells change. Remote link refresh, external defined names, and three-dimensional references are currently unsupported.

## Source layout

| Directory | Responsibility |
| --- | --- |
| [`src/model`](src/model) | Workbook data, cells, styles, and chart bindings |
| [`src/formula`](src/formula) | Formula evaluation, references, and function assistance |
| [`src/io`](src/io) | XLSX, ZIP, and CSV input and output |
| [`src/editor`](src/editor) | Qt grid, cell editing, charts, and undo commands |
| [`src/ui`](src/ui) | Menus, ribbon, dialogs, print preview, and interface text |
| [`tests`](tests) | Workbook round trips, formulas, and native UI regression tests |

## License

OwlOfficeSpreadsheet is distributed under the [MIT License](LICENSE). The ribbon artwork has a [separate copyright notice](resources/ribbon/LICENSE). Qt and libarchive retain their own licenses.
