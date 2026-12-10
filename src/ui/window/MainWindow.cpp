#include "ui/window/MainWindow.h"
#include "ui/UiLanguage.h"
#include "editor/SpreadsheetEditor.h"
#include "io/csv/DelimitedText.h"
#include "io/xlsx/XlsxFile.h"
#include "ui/ribbon/Ribbon.h"
#include "ui/print/SheetPrint.h"

#include <QAction>
#include <QActionGroup>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QStyle>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr QStringView OpenFilter = u"Excel 工作簿与 CSV (*.xlsx *.csv);;Excel 工作簿 (*.xlsx);;CSV 文件 (*.csv)";
constexpr QStringView SaveFilter = u"Excel 工作簿 (*.xlsx)";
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

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_editor(new SpreadsheetEditor(this)), m_compatibility(new QLabel(this))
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
    file->addSeparator();
    file->addAction(uiText(u"打印预览…"), QKeySequence::Print, this, [this] {
        m_editor->finishEditing();
        if (!previewSheetPrint(m_editor->workbook(), m_editor->results(), m_editor->selection(), this))
            QMessageBox::information(this, uiText(u"打印区域"), uiText(u"请选择有数据的区域，最多 30,000 个单元格且不超过 40 列。"));
    });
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
    sheet->addAction(uiText(u"向下填充"), QKeySequence(Qt::CTRL | Qt::Key_D), m_editor, &SpreadsheetEditor::fillDown);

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
    connect(m_editor->history(), &QUndoStack::cleanChanged, this, &MainWindow::updateTitle);
    connect(m_editor, &SpreadsheetEditor::workbookUpdated, this, &MainWindow::updateTitle);
    updateTitle();
}

MainWindow::~MainWindow()
{
    m_editor->history()->disconnect(this);
}

void MainWindow::newWorkbook()
{
    if (!confirmLeave())
        return;
    m_path.clear();
    m_source.clear();
    m_editor->setWorkbook(Workbook::blank());
    updateTitle();
}

void MainWindow::chooseWorkbook()
{
    const auto path = QFileDialog::getOpenFileName(this, uiText(u"打开工作簿"), m_path, uiText(OpenFilter));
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
    if (!confirmLeave())
        return false;
    Workbook book;
    QString error;
    const auto extension = QFileInfo(path).suffix().toLower();
    bool opened = false;
    if (extension == u"csv")
        opened = readCsv(path, book, error);
    else if (extension == u"xlsx")
        opened = readXlsx(path, book, error);
    else
        error = uiText(u"请选择 XLSX 工作簿或 CSV 文件。");
    if (!opened) {
        QMessageBox::warning(this, uiText(u"打开工作簿失败"), error);
        return false;
    }

    m_source = QFileInfo(path).absoluteFilePath();
    book.filePath = m_source;
    m_path = extension == u"xlsx" && book.compatibility.isEmpty() && !book.protectedDocument
        ? m_source : QString{};
    m_editor->setWorkbook(std::move(book));
    rememberWorkbook(m_source);
    updateTitle();
    return true;
}

bool MainWindow::saveWorkbook(bool saveAs)
{
    m_editor->finishEditing();
    const auto &book = m_editor->workbook();
    if (book.protectedDocument)
        return false;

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

    auto path = m_path;
    if (saveAs || path.isEmpty()) {
        auto suggested = path;
        if (suggested.isEmpty()) {
            const QFileInfo source(m_source);
            const auto name = m_source.isEmpty() ? uiText(u"未命名工作簿") : source.completeBaseName();
            const auto suffix = book.compatibility.isEmpty() ? u".xlsx"_s : uiText(u" - 副本.xlsx");
            suggested = m_source.isEmpty() ? name + suffix : source.dir().filePath(name + suffix);
        }
        path = QFileDialog::getSaveFileName(this, uiText(u"保存工作簿"), suggested, uiText(SaveFilter));
        if (path.isEmpty())
            return false;
        if (!path.endsWith(u".xlsx", Qt::CaseInsensitive))
            path += u".xlsx";
    }
    if (!book.compatibility.isEmpty() && canonicalName(path) == canonicalName(m_source)) {
        QMessageBox::warning(this, uiText(u"请选择其他文件名"), uiText(u"此工作簿含有需要保留的 Excel 功能，请另存副本。"));
        return false;
    }

    QString error;
    if (!writeXlsx(path, book, m_editor->results(), error)) {
        QMessageBox::warning(this, uiText(u"保存工作簿失败"), error);
        return false;
    }
    m_source = m_path = QFileInfo(path).absoluteFilePath();
    m_editor->setWorkbookPath(m_path);
    rememberWorkbook(m_path);
    m_editor->clearCompatibility();
    m_editor->history()->setClean();
    statusBar()->show();
    statusBar()->showMessage(uiText(u"已保存 %1").arg(QFileInfo(path).fileName()), 4000);
    updateTitle();
    return true;
}

bool MainWindow::confirmLeave()
{
    m_editor->finishEditing();
    if (m_editor->history()->isClean())
        return true;
    const auto reply = QMessageBox::question(this, uiText(u"保存工作簿"), uiText(u"关闭前要保存对当前工作簿的更改吗？"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (reply == QMessageBox::Save)
        return saveWorkbook();
    return reply == QMessageBox::Discard;
}

void MainWindow::updateTitle()
{
    const auto &book = m_editor->workbook();
    const bool cachedLinks = std::ranges::any_of(book.links, [](const WorkbookLink &link) {
        return !std::ranges::any_of(link.sheets, &LinkedSheet::complete);
    });
    const auto name = m_source.isEmpty() ? uiText(u"未命名工作簿") : QFileInfo(m_source).fileName();
    setWindowTitle(u"%1[*] · OwlOffice Spreadsheet"_s.arg(name));
    setWindowModified(!m_editor->history()->isClean());
    m_save->setEnabled(!book.protectedDocument);
    m_saveAs->setEnabled(!book.protectedDocument);
    if (book.protectedDocument) {
        m_compatibility->setText(uiText(u"此工作簿带有保护或只读设置，当前以只读方式打开。"));
    } else if (!book.compatibility.isEmpty()) {
        auto features = book.compatibility.values();
        features.sort();
        m_compatibility->setText(uiText(u"另存副本时将省略 %1。").arg(features.join(u"、"_s)));
    } else if (cachedLinks) {
        m_compatibility->setText(uiText(u"工作簿含有外部链接。可在「数据 → 工作簿链接」中更新源数据。"));
    }
    m_compatibility->setVisible(book.protectedDocument || !book.compatibility.isEmpty() || cachedLinks);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    event->setAccepted(confirmLeave());
}

}
