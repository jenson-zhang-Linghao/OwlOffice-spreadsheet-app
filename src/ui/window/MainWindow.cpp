#include "ui/window/MainWindow.h"
#include "ui/UiLanguage.h"
#include "editor/SpreadsheetEditor.h"
#include "io/csv/DelimitedText.h"
#include "io/xls/XlsFile.h"
#include "io/xlsx/XlsxFile.h"
#include "model/HomeFormats.h"
#include "ui/ribbon/Ribbon.h"

#include <QAction>
#include <QActionGroup>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <memory>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

struct OpenedWorkbook
{
    Workbook workbook;
    FormulaResults results;
    QSet<int> activeFilter;
    XlsxSource source;
    std::optional<CsvSource> csv;
    QString error;
    bool success = false;
};

QString readStageText(WorkbookReadStage stage)
{
    switch (stage) {
    case WorkbookReadStage::ExtractPackage: return uiText(u"正在解压工作簿…");
    case WorkbookReadStage::ParseWorkbook: return uiText(u"正在解析工作表…");
    case WorkbookReadStage::BuildSheet: return uiText(u"正在载入单元格…");
    case WorkbookReadStage::CalculateFormulas: return uiText(u"正在计算工作簿公式…");
    case WorkbookReadStage::PrepareView: return uiText(u"正在准备工作表视图…");
    case WorkbookReadStage::ReadFile: return uiText(u"正在读取工作簿文件…");
    }
    return {};
}

constexpr QStringView OpenFilter = u"Excel 工作簿与 CSV (*.xlsx *.xls *.csv);;Excel 工作簿 (*.xlsx *.xls);;CSV 文件 (*.csv)";
constexpr QStringView SaveFilter = u"Excel 工作簿 (*.xlsx)";
constexpr QStringView CsvFilter = u"CSV 文件 (*.csv)";
const auto RecentWorkbooksKey = u"files/recentWorkbooks"_s;
constexpr int RecentWorkbooksLimit = 12;

const auto Theme = R"QSS(
QMainWindow { background: #edf2ef; color: #20352c; }
QWidget#spreadsheetRibbon, QFrame#ribbonTop { background: #edf4f0; color: #20352c; }
QFrame#ribbonTop { border-bottom: 1px solid #d5e3db; }
QStackedWidget#ribbonPages, QScrollArea#ribbonScroll, QWidget#ribbonPage { background: #f8fbf9; }
QFrame#ribbonGroup { border-right: 1px solid #dce8e2; }
QLabel#ribbonCaption { color: #506a5f; font-size: 10px; padding-top: 1px; }
QWidget#spreadsheetRibbon QToolButton, QWidget#spreadsheetRibbon QCheckBox { font-size: 14px; }
QWidget#spreadsheetRibbon QCheckBox { color: #203a2f; spacing: 7px; }
QWidget#spreadsheetRibbon QCheckBox:disabled { color: #788980; }
QTabBar#ribbonTabs { font-size: 15px; }
QTabBar#ribbonTabs::tab {
    background: transparent; color: #38594c; border-bottom: 2px solid transparent;
    padding: 7px 14px 6px 14px;
}
QTabBar#ribbonTabs::tab:selected { color: #105740; border-bottom-color: #167757; font-weight: 600; }
QTabBar#ribbonTabs::tab:hover, QToolButton:hover { background: #e4f0e9; }
QToolButton {
    background: transparent; color: #203a2f; border: 1px solid transparent;
    padding: 3px 6px; border-radius: 4px;
}
QToolButton:pressed, QToolButton:checked, QToolButton:open { background: #dceee3; border-color: #bddccc; }
QToolButton:focus { border-color: #8fb4a2; }
QToolButton:disabled { color: #788980; }
QToolButton[quickFile="true"] { background: #f9fcfa; border-color: #cbdcd3; padding: 0; }
QToolButton[quickFile="true"]:hover { background: #deeee5; }
QToolButton[quickFile="true"]::menu-indicator { image: none; width: 0; height: 0; }
QToolButton[ribbonScrollArrow="true"] { background: #e3eee8; border-color: #c2d7cb; padding: 0; }
QToolButton[ribbonScrollArrow="true"]:hover { background: #cfe6d9; }
QToolButton::menu-indicator {
    image: url(:/ribbon/chevronDown.png);
    width: 8px;
    height: 8px;
    subcontrol-position: right center;
}
QToolButton[ribbonDropdown="true"]:hover {
    background: #eef3f9; border-color: #c9d3de;
}
QToolButton[ribbonDropdown="true"]:focus {
    border-color: #819ebc;
}
QToolButton[ribbonDropdown="true"][ribbonPopupOpen="true"] {
    background: #e1edfc; border-color: #a8c7e8;
}
QToolButton[ribbonCompactMenu="true"] {
    padding: 1px 4px;
}
QToolButton[ribbonCompactMenu="true"]::menu-indicator {
    subcontrol-origin: padding;
    subcontrol-position: right center;
}
QToolButton[ribbonSplit="true"]::menu-button {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 14px;
    border: 0;
}
QToolButton[ribbonSplit="true"]:hover::menu-button,
QToolButton[ribbonSplit="true"][ribbonPopupOpen="true"]::menu-button {
    border-left: 1px solid #c9d3de;
}
QToolButton[ribbonSplit="true"]::menu-arrow {
    image: url(:/ribbon/chevronDown.png);
    width: 8px;
    height: 8px;
}
QComboBox, QSpinBox {
    background: #ffffff; color: #243a30; border: 1px solid #cdded4; border-radius: 4px;
    padding: 2px 5px; min-height: 19px;
}
QComboBox:disabled, QSpinBox:disabled { color: #788980; }
QWidget#formulaStrip { background: #eaf2ed; border-top: 1px solid #dce8e2; border-bottom: 1px solid #c8dad0; }
QWidget#formulaStrip QLineEdit {
    background: #ffffff; color: #1c3229; border: 1px solid #c8d9d0; border-radius: 4px;
    padding: 3px 7px; min-height: 20px; selection-background-color: #bfdece; selection-color: #163d2f;
}
QWidget#formulaStrip QLineEdit:focus { border-color: #268664; }
QLabel#formulaIcon { color: #27634d; font-weight: 600; font-size: 15px; padding: 0 3px; }
QTableView#sheetGrid {
    background: white; color: #21352d; outline: 0;
}
QHeaderView::section, QTableCornerButton::section {
    background: #edf4f0; color: #405a50; border: 0;
    border-right: 1px solid #d4e2da; border-bottom: 1px solid #d4e2da;
    padding: 2px 7px; font-size: 11px; font-weight: 500;
}
QHeaderView::section:checked { color: #115742; background: #d6eadf; }
QWidget#sheetStrip { background: #edf4f0; border-top: 1px solid #cedfd5; }
QTabBar#sheetTabs::tab {
    background: transparent; color: #39594d; border: 1px solid transparent;
    border-bottom: 2px solid transparent; padding: 6px 14px;
}
QTabBar#sheetTabs::tab:selected {
    background: #fdfefd; border-color: #d8e7df; border-bottom-color: #167757;
    color: #105740; font-weight: 600;
}
QTabBar#sheetTabs::tab:hover { background: #e4f0e9; }
QWidget#statusStrip { background: #f7faf8; color: #496457; border-top: 1px solid #dce8e2; }
QLabel#unsavedChanges { color: #735419; font-weight: 600; }
QLabel#validationPrompt { background: #eef5fb; color: #23445d; padding: 6px 12px; border-bottom: 1px solid #cfdeeb; }
QLabel#compatibilityNotice {
    background: #fff5de; color: #66501d; padding: 6px 12px; border-bottom: 1px solid #eadbb8;
}
)QSS";

QString canonicalName(const QString &path)
{
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
}

void rememberWorkbook(const QString &path)
{
    const auto normalized = canonicalName(path);
    QSettings settings;
    auto recent = settings.value(RecentWorkbooksKey).toStringList();
    recent.removeAll(normalized);
    recent.prepend(normalized);
    settings.setValue(RecentWorkbooksKey, recent.mid(0, RecentWorkbooksLimit));
}

}

MainWindow::MainWindow(QWidget *parent, QString draftDirectory)
    : QMainWindow(parent), m_editor(new SpreadsheetEditor(this)), m_compatibility(new QLabel(this)),
      m_drafts(std::move(draftDirectory))
{
    setObjectName(u"spreadsheetWindow"_s);
    setMinimumSize(670, 410);
    resize(1260, 790);
    setWindowIcon(QIcon(u":/ribbon/workbookMark.png"_s));
    setStyleSheet(QString::fromUtf8(Theme));

    auto *file = menuBar()->addMenu(uiText(u"文件"));
    auto *newFile = file->addAction(uiText(u"新建"), QKeySequence::New, this, &MainWindow::newWorkbook);
    auto *openFile = file->addAction(uiText(u"打开…"), QKeySequence::Open, this, &MainWindow::chooseWorkbook);
    const auto populateRecent = [this](QMenu &menu) { populateRecentWorkbooks(menu); };
    auto *recent = file->addMenu(uiText(u"最近打开"));
    recent->setObjectName(u"fileRecentWorkbooksMenu"_s);
    connect(recent, &QMenu::aboutToShow, recent, [recent, populateRecent] { populateRecent(*recent); });
    m_save = file->addAction(uiText(u"保存"), QKeySequence::Save, this, [this] { saveWorkbook(); });
    m_saveAs = file->addAction(uiText(u"另存为…"), QKeySequence::SaveAs, this, [this] { saveWorkbook(true); });
    file->addAction(uiText(u"恢复草稿…"), this, [this] { recoverDrafts(true); });
    file->addSeparator();
    file->addAction(uiText(u"页面设置…"), m_editor, &SpreadsheetEditor::editPrintSetup);
    file->addAction(uiText(u"打印预览…"), QKeySequence::Print, m_editor, &SpreadsheetEditor::showPrintPreview);
    file->addSeparator();
    file->addAction(uiText(u"关闭窗口"), QKeySequence::Close, this, &MainWindow::close);
    newFile->setIcon(style()->standardIcon(QStyle::SP_FileIcon));
    openFile->setIcon(style()->standardIcon(QStyle::SP_DialogOpenButton));
    m_save->setIcon(style()->standardIcon(QStyle::SP_DialogSaveButton));

    auto *edit = menuBar()->addMenu(uiText(u"编辑"));
    const auto useLineEdit = [this](auto action) {
        if (auto *line = qobject_cast<QLineEdit *>(focusWidget())) {
            (line->*action)();
            return true;
        }
        return false;
    };
    auto *undo = edit->addAction(uiText(u"撤销"), QKeySequence::Undo, this, [this, useLineEdit] {
        if (!useLineEdit(&QLineEdit::undo)) {
            m_editor->finishEditing();
            m_editor->history()->undo();
        }
    });
    auto *redo = edit->addAction(uiText(u"重做"), QKeySequence::Redo, this, [this, useLineEdit] {
        if (!useLineEdit(&QLineEdit::redo)) {
            m_editor->finishEditing();
            m_editor->history()->redo();
        }
    });
    edit->addSeparator();
    edit->addAction(uiText(u"剪切"), QKeySequence::Cut, this, [this, useLineEdit] {
        if (!useLineEdit(&QLineEdit::cut)) m_editor->copy(true);
    });
    edit->addAction(uiText(u"复制"), QKeySequence::Copy, this, [this, useLineEdit] {
        if (!useLineEdit(&QLineEdit::copy)) m_editor->copy();
    });
    edit->addAction(uiText(u"仅复制可见单元格"), m_editor, &SpreadsheetEditor::copyVisibleCells);
    edit->addAction(uiText(u"粘贴"), QKeySequence::Paste, this, [this, useLineEdit] {
        if (!useLineEdit(&QLineEdit::paste)) m_editor->paste();
    });
    edit->addSeparator();
    edit->addAction(uiText(u"查找…"), QKeySequence::Find, this, [this] { m_editor->findReplace(false); });
    edit->addAction(uiText(u"替换…"), QKeySequence::Replace, this, [this] { m_editor->findReplace(true); });
    auto *sheet = menuBar()->addMenu(uiText(u"工作表"));
    sheet->addAction(uiText(u"新增工作表"), m_editor, &SpreadsheetEditor::addSheet);
    sheet->addAction(uiText(u"重命名…"), m_editor, &SpreadsheetEditor::renameSheet);
    sheet->addAction(uiText(u"取消隐藏…"), m_editor, &SpreadsheetEditor::unhideSheet);
    const auto addFill = [this, sheet](QStringView label, Qt::Key key, void (SpreadsheetEditor::*fill)()) {
        auto *action = sheet->addAction(uiText(label), this, [this, fill] {
            if (!qobject_cast<QLineEdit *>(focusWidget()))
                (m_editor->*fill)();
        });
        QList<QKeySequence> shortcuts{QKeySequence(Qt::CTRL | key)};
#ifdef Q_OS_MACOS
        shortcuts.append(QKeySequence(Qt::META | key));
#endif
        action->setShortcuts(shortcuts);
        action->setAutoRepeat(false);
    };
    addFill(u"向下填充", Qt::Key_D, &SpreadsheetEditor::fillDown);
    addFill(u"向右填充", Qt::Key_R, &SpreadsheetEditor::fillRight);
    sheet->addAction(uiText(u"批量输入…"), m_editor, &SpreadsheetEditor::inputSelectionDialog);

    auto *languages = menuBar()->addMenu(uiText(u"语言"));
    languages->setObjectName(u"languageMenu"_s);
    auto *languageChoices = new QActionGroup(languages);
    const auto languageChoice = [&](const QString &name, UiLanguage language) {
        auto *action = languages->addAction(name, this, [this, language] {
            saveUiLanguagePreference(language);
            if (language != uiLanguage()) {
                QMessageBox::information(this, uiText(u"语言"),
                    uiText(u"重新启动 OwlOffice Spreadsheet 后将使用所选语言。"));
            }
        });
        languageChoices->addAction(action);
        action->setCheckable(true);
        action->setChecked(language == uiLanguage());
    };
    languageChoice(u"简体中文"_s, UiLanguage::SimplifiedChinese);
    languageChoice(u"English"_s, UiLanguage::English);

    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(new Ribbon(*m_editor, {undo, redo, newFile, openFile, m_save}, populateRecent, central));
    layout->addWidget(m_compatibility);
    layout->addWidget(m_editor, 1);
    m_compatibility->setObjectName(u"compatibilityNotice"_s);
    m_compatibility->setWordWrap(true);
    m_compatibility->setTextFormat(Qt::PlainText);
    setCentralWidget(central);
    statusBar()->hide();
    connect(m_editor, &SpreadsheetEditor::notice, this, [this](const QString &message) {
        statusBar()->show();
        statusBar()->showMessage(message, 4500);
    });
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString &message) {
        if (message.isEmpty())
            statusBar()->hide();
    });
    connect(m_editor, &SpreadsheetEditor::modifiedChanged, this, &MainWindow::setWindowModified);
    connect(m_editor, &SpreadsheetEditor::workbookUpdated, this, &MainWindow::updateTitle);
    m_draftTimer.setSingleShot(true);
    connect(&m_draftTimer, &QTimer::timeout, this, &MainWindow::saveDraft);
    connect(&m_draftWorker, &QFutureWatcherBase::finished, this, &MainWindow::draftWriteFinished);
    connect(m_editor, &SpreadsheetEditor::draftChanged, this, &MainWindow::scheduleDraft);
    updateTitle();
}

MainWindow::~MainWindow()
{
    m_editor->disconnect(this);
}

void MainWindow::newWorkbook()
{
    if (!confirmLeave())
        return;
    discardCurrentDraft();
    m_path.clear();
    m_source.clear();
    m_draftOrigin.clear();
    m_recovered = false;
    m_xlsxSource = {};
    m_csvSource.reset();
    m_editor->setWorkbook(Workbook::blank());
    updateTitle();
}

void MainWindow::chooseWorkbook()
{
    if (m_opening || m_saving || m_confirmingLeave)
        return;
    QString path;
    {
        const QScopedValueRollback opening(m_opening, true);
        if (!m_editor->finishEditing(true))
            return;
        path = QFileDialog::getOpenFileName(this, uiText(u"打开工作簿"), m_path, uiText(OpenFilter));
    }
    if (!path.isEmpty())
        openPath(path);
}

void MainWindow::populateRecentWorkbooks(QMenu &menu)
{
    const auto paths = QSettings().value(RecentWorkbooksKey).toStringList().mid(0, RecentWorkbooksLimit);
    menu.clear();
    menu.setToolTipsVisible(true);
    if (paths.isEmpty()) {
        menu.addAction(uiText(u"暂无最近打开的文件"))->setEnabled(false);
        return;
    }
    QHash<QString, int> names;
    for (const auto &path : paths)
        ++names[QFileInfo(path).fileName().toCaseFolded()];
    for (const auto &path : paths) {
        const QFileInfo file(path);
        const auto name = file.fileName();
        auto label = names.value(name.toCaseFolded()) > 1 ? u"%1 — %2"_s.arg(name, file.absolutePath()) : name;
        const bool available = file.isFile();
        if (!available)
            label += uiText(u"（文件不可用）");
        label.replace(u"&"_s, u"&&"_s).replace(u'\t', u' ').replace(u'\n', u' ').replace(u'\r', u' ');
        auto *action = menu.addAction(label, this, [this, path] { openPath(path); });
        action->setToolTip(path);
        action->setEnabled(available);
    }
}

bool MainWindow::openPath(const QString &path)
{
    if (m_opening || m_saving || m_confirmingLeave)
        return false;
    const QFileInfo source(path);
    const auto extension = source.suffix().toLower();
    if (extension != u"xlsx" && extension != u"xls" && extension != u"csv") {
        const QScopedValueRollback opening(m_opening, true);
        QMessageBox::warning(this, uiText(u"打开工作簿失败"), uiText(u"请选择 XLSX、XLS 工作簿或 CSV 文件。"));
        return false;
    }
    if (!confirmLeave())
        return false;
    std::shared_ptr<DraftSlot> recovery;
    {
        const QScopedValueRollback opening(m_opening, true);
        const auto entries = m_drafts.entries(canonicalName(path));
        if (!entries.isEmpty())
            recovery = chooseDraft(entries, true);
    }
    if (recovery)
        return restoreDraft(std::move(recovery));
    const QScopedValueRollback opening(m_opening, true);
    statusBar()->clearMessage();

    QDialog loading(this);
    loading.setObjectName(u"workbookLoadDialog"_s);
    loading.setWindowTitle(uiText(u"打开工作簿"));
    loading.setWindowModality(Qt::ApplicationModal);
    loading.setMinimumWidth(320);
    auto *layout = new QVBoxLayout(&loading);
    auto *fileName = new QLabel(source.fileName(), &loading);
    fileName->setTextFormat(Qt::PlainText);
    fileName->setWordWrap(true);
    fileName->setMaximumWidth(460);
    layout->addWidget(fileName);
    auto *stage = new QLabel(&loading);
    stage->setObjectName(u"workbookLoadStage"_s);
    layout->addWidget(stage);
    auto *bar = new QProgressBar(&loading);
    bar->setObjectName(u"workbookLoadProgress"_s);
    bar->setAccessibleName(uiText(u"打开进度"));
    bar->setRange(0, 0);
    layout->addWidget(bar);
    auto *buttons = new QDialogButtonBox(&loading);
    buttons->addButton(uiText(u"取消打开"), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &loading, &QDialog::reject);

    const auto progress = std::make_shared<WorkbookReadProgress>();
    QEventLoop wait;
    QElapsedTimer elapsed;
    QTimer showProgress;
    showProgress.setInterval(50);
    connect(&showProgress, &QTimer::timeout, &loading, [&] {
        if (elapsed.elapsed() < 150)
            return;
        const auto state = progress->snapshot();
        stage->setText(readStageText(state.stage));
        const int maximum = state.percent < 0 ? 0 : 100;
        if (bar->maximum() != maximum)
            bar->setRange(0, maximum);
        if (maximum)
            bar->setValue(state.percent);
        if (!loading.isVisible())
            loading.show();
    });
    QShortcut escape(QKeySequence(Qt::Key_Escape), this);
    connect(&escape, &QShortcut::activated, &loading, &QDialog::reject);
    connect(&loading, &QDialog::rejected, &wait, [&] {
        progress->stop.request_stop();
        wait.quit();
    });

    QFutureWatcher<OpenedWorkbook> watcher;
    connect(&watcher, &QFutureWatcherBase::finished, &wait, &QEventLoop::quit);
    auto future = QtConcurrent::run([path = source.absoluteFilePath(), extension, progress] {
        OpenedWorkbook result;
        auto &book = result.workbook;
        if (extension == u"csv")
            result.success = readCsv(path, book, result.error, progress.get(), &result.csv.emplace());
        else if (extension == u"xls")
            result.success = readXls(path, book, result.error, progress.get());
        else
            result.success = readXlsx(path, book, result.error, progress.get(), &result.source, &result.results);
        const auto stop = progress->stop.get_token();
        if (result.success && !stop.stop_requested()) {
            book.filePath = path;
            if (extension != u"xlsx")
                result.results = calculate(book, stop, progress.get());
            if (!stop.stop_requested()) {
                progress->begin(WorkbookReadStage::PrepareView);
                result.activeFilter = filteredRows(book.sheets.at(book.active), result.results, book.active, stop, book.date1904);
            }
        }
        return result;
    });
    watcher.setFuture(future);
    const bool editorEnabled = centralWidget()->isEnabled();
    const bool menuEnabled = menuBar()->isEnabled();
    centralWidget()->setEnabled(false);
    menuBar()->setEnabled(false);
    elapsed.start();
    showProgress.start();
    if (!future.isFinished())
        wait.exec();
    showProgress.stop();
    loading.hide();
    menuBar()->setEnabled(menuEnabled);
    centralWidget()->setEnabled(editorEnabled);

    if (progress->stop.stop_requested() || !future.isFinished()) {
        progress->stop.request_stop();
        statusBar()->show();
        statusBar()->showMessage(uiText(u"已取消打开，当前工作簿仍可继续编辑。"), 3500);
        return false;
    }
    auto loaded = future.takeResult();
    if (!loaded.success) {
        QMessageBox::warning(this, uiText(u"打开工作簿失败"), loaded.error);
        return false;
    }
    discardCurrentDraft();
    m_source = loaded.workbook.filePath;
    m_draftOrigin = canonicalName(m_source);
    m_recovered = false;
    m_path = extension == u"csv" || (extension == u"xlsx" && loaded.workbook.compatibility.isEmpty()
                                     && !loaded.workbook.protectedDocument)
        ? m_source : QString{};
    m_xlsxSource = std::move(loaded.source);
    m_csvSource = std::move(loaded.csv);
    m_savedWorkbookEditRevision = 0;
    m_editor->setWorkbook(std::move(loaded.workbook), std::move(loaded.results), std::move(loaded.activeFilter));
    rememberWorkbook(m_source);
    updateTitle();
    return true;
}

bool MainWindow::saveWorkbook(bool saveAs)
{
    if (m_opening || m_saving || m_confirmingLeave || m_editor->workbook().protectedDocument)
        return false;
    const QScopedValueRollback saving(m_saving, true);
    if (!m_editor->finishEditing(true))
        return false;
    const auto &book = m_editor->workbook();

    QString error;
    const bool hasXlsxSource = !m_xlsxSource.parts.isEmpty();
    if (m_csvSource && !saveAs && book.sheets.size() == 1)
        return saveCsvToPath(m_source);
    if (hasXlsxSource && !saveAs && m_editor->workbookEditRevision() == m_savedWorkbookEditRevision) {
        const auto result = saveXlsxValues(m_source, book, m_xlsxSource, error);
        if (result == XlsxValueSave::Saved) {
            finishSave(m_source);
            return true;
        }
        if (result == XlsxValueSave::Failed) {
            QMessageBox::warning(this, uiText(u"保存工作簿失败"), error);
            return false;
        }
    }

    if (!book.compatibility.isEmpty()) {
        auto features = book.compatibility.values();
        features.sort();
        QMessageBox dialog(QMessageBox::Question, uiText(u"保存为兼容副本"),
            uiText(u"另存副本会省略以下内容。\n\n%1\n\n原文件将保留。").arg(features.join(u"、"_s)),
            QMessageBox::NoButton, this);
        auto *cancel = dialog.addButton(uiText(u"取消"), QMessageBox::RejectRole);
        auto *saveCopy = dialog.addButton(uiText(u"另存副本…"), QMessageBox::AcceptRole);
        dialog.setDefaultButton(cancel);
        dialog.setEscapeButton(cancel);
        dialog.exec();
        if (dialog.clickedButton() != saveCopy)
            return false;
    }

    auto path = book.compatibility.isEmpty() && !m_csvSource ? m_path : QString{};
    if (saveAs || path.isEmpty()) {
        auto suggested = path;
        if (suggested.isEmpty()) {
            const QFileInfo source(m_source);
            const auto name = m_source.isEmpty() ? uiText(u"未命名工作簿") : source.completeBaseName();
            const auto suffix = m_recovered ? uiText(u" - 恢复.xlsx") : m_csvSource && saveAs ? u".csv"_s
                : book.compatibility.isEmpty() ? u".xlsx"_s : uiText(u" - 副本.xlsx");
            suggested = m_source.isEmpty() ? name + suffix : source.dir().filePath(name + suffix);
        }
        const auto xlsx = uiText(SaveFilter);
        const auto csv = uiText(CsvFilter);
        auto selected = m_csvSource && saveAs ? csv : xlsx;
        const auto choices = m_csvSource ? xlsx + u";;" + csv : xlsx;
        path = QFileDialog::getSaveFileName(this, uiText(u"保存工作簿"), suggested, choices, &selected);
        if (path.isEmpty())
            return false;
        if (m_csvSource && (path.endsWith(u".csv", Qt::CaseInsensitive)
            || (selected == csv && !path.endsWith(u".xlsx", Qt::CaseInsensitive)))) {
            if (!path.endsWith(u".csv", Qt::CaseInsensitive))
                path += u".csv";
            return saveCsvToPath(path);
        }
        if (!path.endsWith(u".xlsx", Qt::CaseInsensitive))
            path += u".xlsx";
    }
    const auto destination = canonicalName(path);
    const bool samePath = !m_source.isEmpty() && destination == canonicalName(m_source);
    if (m_recovered && !m_draftOrigin.isEmpty() && (samePath || destination == m_draftOrigin)) {
        QMessageBox::warning(this, uiText(u"请选择其他文件名"), uiText(u"恢复的草稿需要另存副本，原文件保持不变。"));
        return false;
    }
    const bool importedXls = QFileInfo(m_source).suffix().compare(u"xls", Qt::CaseInsensitive) == 0;
    if (samePath && (!book.compatibility.isEmpty() || m_csvSource || importedXls)) {
        QMessageBox::warning(this, uiText(u"请选择其他文件名"), uiText(m_csvSource || importedXls
            ? u"另存为不同格式时，请选择其他文件路径。" : u"此工作簿含有需要保留的 Excel 功能，请另存副本。"));
        return false;
    }

    const bool overwritingSource = hasXlsxSource && samePath;
    if ((overwritingSource && !matchesXlsxSource(m_source, m_xlsxSource, error))
        || !writeXlsx(path, book, m_editor->results(), error, &m_xlsxSource)) {
        QMessageBox::warning(this, uiText(u"保存工作簿失败"), error);
        return false;
    }
    m_savedWorkbookEditRevision = m_editor->workbookEditRevision();
    m_csvSource.reset();
    m_editor->clearCompatibility();
    finishSave(path);
    return true;
}

bool MainWindow::saveCsvToPath(const QString &path)
{
    const auto &book = m_editor->workbook();
    const bool multipleSheets = book.sheets.size() > 1;
    if (multipleSheets && QMessageBox::question(this, uiText(u"保存 CSV"),
            uiText(u"CSV 只能保存当前工作表的值。要保留全部工作表，请另存为 XLSX。是否只保存当前表？"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return false;

    const bool samePath = canonicalName(path) == canonicalName(m_source);
    CsvSource saved;
    QString error;
    if (!writeCsv(path, book, m_editor->results(), *m_csvSource, samePath, saved, error)) {
        QMessageBox::warning(this, uiText(u"保存工作簿失败"), error);
        return false;
    }
    if (multipleSheets) {
        if (samePath)
            m_csvSource = std::move(saved);
        statusBar()->show();
        statusBar()->showMessage(uiText(u"已保存当前工作表为 CSV。其他工作表的更改仍未保存。"), 5000);
    } else {
        m_csvSource = std::move(saved);
        m_xlsxSource = {};
        finishSave(path);
        statusBar()->showMessage(uiText(u"已保存 CSV。公式按计算结果写入。"), 4500);
    }
    return true;
}

void MainWindow::finishSave(const QString &path)
{
    discardCurrentDraft();
    m_source = m_path = QFileInfo(path).absoluteFilePath();
    m_draftOrigin = canonicalName(m_source);
    m_recovered = false;
    m_editor->setWorkbookPath(m_path);
    rememberWorkbook(m_path);
    m_editor->history()->setClean();
    statusBar()->show();
    statusBar()->showMessage(uiText(u"已保存 %1").arg(QFileInfo(path).fileName()), 4000);
    updateTitle();
}

bool MainWindow::confirmLeave()
{
    if (m_opening || m_saving || m_confirmingLeave)
        return false;
    int reply;
    {
        const QScopedValueRollback confirming(m_confirmingLeave, true);
        if (!m_editor->finishEditing(true))
            return false;
        if (!m_editor->hasUnsavedChanges())
            return true;
        const auto fileName = m_source.isEmpty() ? uiText(u"未命名工作簿") : QFileInfo(m_source).fileName();
        QMessageBox prompt(QMessageBox::Question, uiText(u"保存工作簿"),
            uiText(u"要保存对“%1”的更改吗？").arg(fileName),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
        prompt.setTextFormat(Qt::PlainText);
        prompt.setDefaultButton(QMessageBox::Save);
        prompt.setEscapeButton(QMessageBox::Cancel);
        reply = prompt.exec();
    }
    if (reply == QMessageBox::Save)
        return saveWorkbook() && !m_editor->hasUnsavedChanges();
    return reply == QMessageBox::Discard;
}

void MainWindow::updateTitle()
{
    const auto &book = m_editor->workbook();
    const bool cachedLinks = std::ranges::any_of(book.links, [](const WorkbookLink &link) {
        return !std::ranges::any_of(link.sheets, &LinkedSheet::complete);
    });
    const auto source = QFileInfo(m_source);
    const bool importedXls = source.suffix().compare(u"xls", Qt::CaseInsensitive) == 0;
    const auto name = m_source.isEmpty() ? uiText(u"未命名工作簿") : source.fileName();
    setWindowTitle(u"%1[*] · OwlOffice Spreadsheet"_s.arg(name));
    setWindowModified(m_editor->hasUnsavedChanges());
    m_save->setEnabled(!book.protectedDocument);
    m_saveAs->setEnabled(!book.protectedDocument);
    if (book.protectedDocument) {
        m_compatibility->setText(uiText(u"此工作簿带有保护或只读设置，当前以只读方式打开。"));
    } else if (m_recovered) {
        m_compatibility->setText(uiText(u"已恢复本地草稿。请将更改另存为 XLSX 副本。"));
    } else if (!book.compatibility.isEmpty()) {
        auto features = book.compatibility.values();
        features.sort();
        m_compatibility->setText(uiText(importedXls ? u"将另存为 XLSX。以下内容无法完整转换：%1。" : u"另存副本时将省略 %1。")
            .arg(features.join(u"、"_s)));
    } else if (importedXls) {
        m_compatibility->setText(uiText(u"已导入旧版 XLS。保存时将创建 XLSX 工作簿。"));
    } else if (m_csvSource) {
        m_compatibility->setText(uiText(u"CSV 保存工作表的值。要保留公式、格式和多个工作表，请另存为 XLSX。"));
    } else if (cachedLinks) {
        m_compatibility->setText(uiText(u"工作簿含有外部链接。可在「数据 → 工作簿链接」中更新源数据。"));
    }
    m_compatibility->setVisible(m_recovered || book.protectedDocument || !book.compatibility.isEmpty() || importedXls || m_csvSource.has_value() || cachedLinks);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    const bool accepted = confirmLeave();
    if (accepted)
        discardCurrentDraft();
    event->setAccepted(accepted);
}

}
