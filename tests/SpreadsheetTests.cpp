#include "SpreadsheetTests.h"
#include "editor/SheetModel.h"
#include "editor/SheetView.h"
#include "editor/SpreadsheetEditor.h"
#include "formula/FormulaAssistance.h"
#include "formula/FormulaEngine.h"
#include "formula/References.h"
#include "io/csv/DelimitedText.h"
#include "io/xls/XlsFile.h"
#include "io/xlsx/XlsxFile.h"
#include "io/zip/ZipPackage.h"
#include "model/CellInput.h"
#include "model/DataValidation.h"
#include "model/HomeFormats.h"
#include "model/NumberFormat.h"
#include "ui/ribbon/ChoiceMenus.h"
#include "ui/UiLanguage.h"
#include "formula/FunctionCatalog.h"
#include "ui/window/MainWindow.h"
#include "ui/print/SheetPrint.h"

#include <QHeaderView>
#include <QInputMethodEvent>
#include <QColorDialog>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QStringEncoder>
#include <QStringDecoder>
#include <QTimer>
#include <QToolButton>
#include <QtTest>
#include <QUndoStack>
#include <QWindow>

using namespace hump;
using namespace Qt::StringLiterals;

namespace {

void enter(Workbook &book, int sheet, QStringView address, const QString &text)
{
    const auto at = Address::parse(address);
    book.sheets[sheet].setCell(at, inputCell(book, book.sheets.at(sheet).cell(at), text));
}

Value result(const Workbook &book, const FormulaResults &results, int sheet, QStringView address)
{
    const auto at = Address::parse(address);
    return calculatedValue(book.sheets.at(sheet).cell(at), results, sheet, at);
}

}

void SpreadsheetTests::formulas()
{
    auto book = Workbook::blank();
    book.sheets.append(Sheet(u"数据 表"_s));
    enter(book, 1, u"A1", u"7"_s);
    enter(book, 1, u"A3", u"11"_s);
    enter(book, 0, u"A1", u"=SUM('数据 表'!$A$1:A3)"_s);
    enter(book, 0, u"A2", u"=IF(A1>10,A1^2,1/0)"_s);
    enter(book, 0, u"A3", u"=IFERROR(1/0,\"成功\")"_s);
    enter(book, 0, u"A4", u"=B4"_s);
    enter(book, 0, u"B4", u"=A4+1"_s);
    enter(book, 0, u"A5", u"=ROUND(1.005,2)"_s);
    enter(book, 0, u"A6", u"=SUM(2^3^2,-2^2,50%+10%)"_s);
    enter(book, 0, u"A7", u"=A1&\"笔\""_s);
    enter(book, 0, u"A8", u"=COUNTA('数据 表'!A1:A3)"_s);
    enter(book, 0, u"A9", u"=SUM(#REF!:A2)"_s);
    auto cache = book.sheets.at(0).cell({10, 0});
    cache.formula = u"UNSUPPORTED(A1)"_s;
    cache.savedResult = Value::numeric(18);
    book.sheets[0].setCell({10, 0}, cache);
    const auto values = calculate(book);
    QCOMPARE(result(book, values, 0, u"A1"), Value::numeric(18));
    QCOMPARE(result(book, values, 0, u"A2"), Value::numeric(324));
    QCOMPARE(result(book, values, 0, u"A3"), Value::string(u"成功"_s));
    QCOMPARE(result(book, values, 0, u"A4"), Value::error(u"#CIRC!"_s));
    QCOMPARE(result(book, values, 0, u"A5"), Value::numeric(1.01));
    QCOMPARE(result(book, values, 0, u"A6"), Value::numeric(68.6));
    QCOMPARE(result(book, values, 0, u"A7"), Value::string(u"18笔"_s));
    QCOMPARE(result(book, values, 0, u"A8"), Value::numeric(2));
    QCOMPARE(result(book, values, 0, u"A9"), Value::error(u"#REF!"_s));
    QCOMPARE(result(book, values, 0, u"A11"), Value::numeric(18));
    enter(book, 1, u"A1", u"9"_s);
    QCOMPARE(result(book, calculate(book), 0, u"A2"), Value::numeric(400));
}

void SpreadsheetTests::references()
{
    QCOMPARE(Address::parse(u"$XFD$1048576").name(), u"XFD1048576"_s);
    QVERIFY(!Address::parse(u"XFE1").isValid());
    QCOMPARE(Range::parse(u"D12:A1").name(), u"A1:D12"_s);
    QCOMPARE(shiftFormula(u"SUM($A1,A$2,'年 报'!B3,\"B3\",COUNTA(A2),1E2)"_s, 2, 1),
             u"SUM($A3,B$2,'年 报'!C5,\"B3\",COUNTA(B4),1E2)"_s);
    QCOMPARE(renameFormulaSheet(u"'年 报'!B3+\"'年 报'!A1\""_s, u"年 报"_s, u"收入'明细"_s),
             u"'收入''明细'!B3+\"'年 报'!A1\""_s);
    QCOMPARE(changeFormulaAxis(u"SUM(Sheet1!$A$1:A5)+B3"_s, u"Sheet2"_s, u"Sheet1"_s, true, 0, -1),
             u"SUM(Sheet1!$A$1:A4)+B3"_s);
    QCOMPARE(changeFormulaAxis(u"SUM(A1:A5)+B3"_s, u"Sheet1"_s, u"Sheet1"_s, true, 2, -1),
             u"SUM(A1:A4)+#REF!"_s);
}

void SpreadsheetTests::formulaLibrary()
{
    auto book = Workbook::blank();
    book.sheets.append(Sheet(u"历史 数据"_s));
    enter(book, 1, u"A1", u"10"_s);
    enter(book, 1, u"A2", u"20"_s);
    enter(book, 1, u"A3", u"30"_s);
    enter(book, 1, u"B1", u"甲公司"_s);
    enter(book, 1, u"B2", u"乙公司"_s);
    enter(book, 1, u"B3", u"丙公司"_s);
    enter(book, 0, u"A1", u"=VLOOKUP(20,'历史 数据'!A1:B3,2,FALSE)"_s);
    enter(book, 0, u"A2", u"=VLOOKUP(29,'历史 数据'!A1:B3,2)"_s);
    enter(book, 0, u"A3", u"=MATCH(\"乙*\",'历史 数据'!B1:B3,0)"_s);
    enter(book, 0, u"A4", u"=INDEX('历史 数据'!A1:B3,3,2)"_s);
    enter(book, 0, u"A5", u"=INDEX('历史 数据'!A1:B3,4,2)"_s);
    enter(book, 0, u"A6", u"=PV(100%,2,-10)"_s);
    enter(book, 0, u"A7", u"=FV(100%,2,-10)"_s);
    enter(book, 0, u"A8", u"=PMT(0%,10,1000)"_s);
    enter(book, 0, u"B1", u"=DATE(1900,3,0)"_s);
    enter(book, 0, u"B2", u"=DAY(B1)"_s);
    enter(book, 0, u"B3", u"=YEAR(DATE(2025,13,1))"_s);
    enter(book, 0, u"B4", u"=MONTH(\"2026-08-10\")"_s);
    enter(book, 0, u"B5", u"=TODAY()"_s);
    enter(book, 0, u"B6", u"=DAY(1E20)"_s);
    enter(book, 1, u"D1", u"=A1*2"_s);
    enter(book, 1, u"D2", u"=A2*2"_s);
    enter(book, 0, u"C1", u"='历史 数据'!D1+1"_s);
    const auto values = calculate(book);
    QCOMPARE(result(book, values, 0, u"A1"), Value::string(u"乙公司"_s));
    QCOMPARE(result(book, values, 0, u"A2"), Value::string(u"乙公司"_s));
    QCOMPARE(result(book, values, 0, u"A3"), Value::numeric(2));
    QCOMPARE(result(book, values, 0, u"A4"), Value::string(u"丙公司"_s));
    QCOMPARE(result(book, values, 0, u"A5"), Value::error(u"#REF!"_s));
    QCOMPARE(result(book, values, 0, u"A6"), Value::numeric(7.5));
    QCOMPARE(result(book, values, 0, u"A7"), Value::numeric(30));
    QCOMPARE(result(book, values, 0, u"A8"), Value::numeric(-100));
    QCOMPARE(result(book, values, 0, u"B1"), Value::numeric(60));
    QCOMPARE(book.style(book.sheets.at(0).cell({0, 1}).style).numberFormat, u"yyyy-mm-dd"_s);
    QCOMPARE(result(book, values, 0, u"B2"), Value::numeric(29));
    QCOMPARE(result(book, values, 0, u"B3"), Value::numeric(2026));
    QCOMPARE(result(book, values, 0, u"B4"), Value::numeric(8));
    QCOMPARE(result(book, values, 0, u"B5"), Value::numeric(*excelDateSerial(QDate::currentDate(), false)));
    QCOMPARE(result(book, values, 0, u"B6"), Value::error(u"#NUM!"_s));

    enter(book, 1, u"A1", u"11"_s);
    enter(book, 1, u"A2", u"21"_s);
    const auto partial = calculateSheet(book, 0, values);
    QCOMPARE(result(book, partial, 0, u"C1"), Value::numeric(23));
    QCOMPARE(result(book, partial, 1, u"D1"), Value::numeric(22));
    QCOMPARE(result(book, partial, 1, u"D2"), Value::numeric(40));
    book.date1904 = true;
    enter(book, 0, u"B1", u"=DATE(1904,1,1)"_s);
    enter(book, 0, u"B2", u"=YEAR(B1)"_s);
    const auto dated = calculate(book);
    QCOMPARE(result(book, dated, 0, u"B1"), Value::numeric(0));
    QCOMPARE(result(book, dated, 0, u"B2"), Value::numeric(1904));
}

void SpreadsheetTests::workbookLinksRoundTrip()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(QDir(directory.path()).mkdir(u"源 文件"_s));
    const auto refPath = directory.filePath(u"源 文件/预算 #1.xlsx"_s);
    const auto path = directory.filePath(u"汇总.xlsx"_s);
    auto book = Workbook::blank();
    book.filePath = path;
    WorkbookLink link;
    link.target = workbookLinkTarget(refPath);
    LinkedSheet other{u"部门 O'Brien"_s, {}, true};
    other.cells.insert(Address{0, 0}.key(), Value::numeric(13));
    other.cells.insert(Address{2, 0}.key(), Value::numeric(17));
    other.cells.insert(Address{0, 1}.key(), Value::string(u"匹配 _x0041_"_s));
    other.cells.insert(Address{0, 2}.key(), Value::boolean(true));
    other.cells.insert(Address{0, 3}.key(), Value::error(u"#N/A"_s));
    other.cells.insert(Address{98, 25}.key(), Value::string(u"未引用的内容"_s));
    link.sheets.append(other);
    book.links.append(link);
    book.sheets[0].name = other.name;
    enter(book, 0, u"A1", u"=SUM('[1]部门 O''Brien'!$A$1:$A$3)"_s);
    enter(book, 0, u"A2", u"='[1]部门 O''Brien'!$B$1"_s);
    enter(book, 0, u"A3", u"='[1]部门 O''Brien'!$C$1"_s);
    enter(book, 0, u"A4", u"='[1]部门 O''Brien'!$D$1"_s);
    enter(book, 0, u"A5", u"=INDEX('[1]部门 O''Brien'!$A$1:$A$3,3)"_s);
    enter(book, 0, u"A6", u"=A1+10"_s);
    enter(book, 0, u"A7", u"=SUM('[1]部门 O''Brien'!$A:$A)"_s);
    enter(book, 0, u"A8", u"=COUNT('[1]部门 O''Brien'!$1:$1)"_s);
    const auto values = calculate(book);
    QCOMPARE(result(book, values, 0, u"A1"), Value::numeric(30));
    QCOMPARE(result(book, values, 0, u"A2"), Value::string(u"匹配 _x0041_"_s));
    QCOMPARE(result(book, values, 0, u"A3"), Value::boolean(true));
    QCOMPARE(result(book, values, 0, u"A4"), Value::error(u"#N/A"_s));
    QCOMPARE(result(book, values, 0, u"A5"), Value::numeric(17));
    QCOMPARE(result(book, values, 0, u"A6"), Value::numeric(40));
    QCOMPARE(result(book, values, 0, u"A7"), Value::numeric(30));
    QCOMPARE(result(book, values, 0, u"A8"), Value::numeric(1));
    QVERIFY(cellInputText(book, book.sheets.first().cell({0, 0})).contains(u"[预算 #1.xlsx]部门 O''Brien"));
    QCOMPARE(shiftFormula(u"[1]Sheet1!A1:$B$5"_s, 2, 1), u"[1]Sheet1!B3:$B$5"_s);
    QCOMPARE(shiftFormula(u"SUM([1]Sheet1!A:$B,[1]Sheet1!1:$2)"_s, 2, 1), u"SUM([1]Sheet1!B:$B,[1]Sheet1!3:$2)"_s);
    QCOMPARE(changeFormulaAxis(u"'[1]部门 O''Brien'!$A$1:$A$3"_s, other.name, other.name, true, 0, 3),
        u"'[1]部门 O''Brien'!$A$1:$A$3"_s);
    QCOMPARE(renameFormulaSheet(u"'[1]部门 O''Brien'!A1"_s, other.name, u"新名称"_s), u"'[1]部门 O''Brien'!A1"_s);
    QCOMPARE(rewriteExternalReferences(uR"(IF(A1,"[1]Sheet1!A1",[1]Sheet1!A1))"_s,
        [](const FormulaReference &ref) { return externalQualifier(u"2"_s, ref.sheet); }),
        uR"(IF(A1,"[1]Sheet1!A1",[2]Sheet1!A1))"_s);

    QString error;
    QVERIFY2(writeXlsx(path, book, values, error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    const auto xml = parts.value(u"xl/externalLinks/externalLink1.xml"_s);
    QVERIFY(xml.contains("sheetId=\"0\""));
    QVERIFY(xml.contains("r=\"A2\""));
    QVERIFY(!xml.contains("r=\"Z99\""));
    const auto rels = parts.value(u"xl/externalLinks/_rels/externalLink1.xml.rels"_s);
    QVERIFY(rels.contains("/externalLinkPath"));
    QVERIFY(rels.contains("TargetMode=\"External\""));
    QVERIFY(rels.contains("%20%231.xlsx"));
    QVERIFY(!rels.contains("file:"));
    QVERIFY(parts.value(u"xl/workbook.xml"_s).contains("<externalReferences>"));
    QVERIFY(parts.value(u"xl/worksheets/sheet1.xml"_s).contains("[1]"));

    Workbook reopened;
    // The source does not exist. Opening and calculating use only the standard saved cache.
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY(reopened.compatibility.isEmpty());
    QCOMPARE(reopened.links.first().target, workbookLinkTarget(refPath));
    const auto reopenedValues = calculate(reopened);
    for (int row = 1; row <= 8; ++row) {
        const auto address = u"A%1"_s.arg(row);
        QCOMPARE(result(reopened, reopenedValues, 0, address), result(book, values, 0, address));
    }
    QVERIFY(!reopened.links.first().sheets.first().complete);
    const auto moved = directory.filePath(u"移走后"_s);
    QVERIFY(QDir().mkdir(moved));
    const auto movedPath = QDir(moved).filePath(u"目的地.xlsx"_s);
    QVERIFY(QFile::copy(path, movedPath));
    QVERIFY2(readXlsx(movedPath, reopened, error), qPrintable(error));
    QCOMPARE(localWorkbookLinkPath(reopened.links.first().target), QDir(moved).filePath(u"源 文件/预算 #1.xlsx"_s));

    // A workbook created by another writer can have only a partial external cell cache.
    // Preserve the dependent formula's saved result when its whole range cannot be verified.
    reopened.links[0].sheets[0].cells.remove(Address{1, 0}.key());
    QCOMPARE(result(reopened, calculate(reopened), 0, u"A1"), Value::numeric(30));
}

void SpreadsheetTests::workbookLinkCommands()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto sourcePath = directory.filePath(u"年度 预算.xlsx"_s);
    const auto alternate = directory.filePath(u"更新版.xlsx"_s);
    const auto destination = directory.filePath(u"汇总.xlsx"_s);
    auto source = Workbook::blank();
    source.sheets[0].name = u"年 报"_s;
    enter(source, 0, u"A1", u"10"_s);
    enter(source, 0, u"A2", u"20"_s);
    enter(source, 0, u"B1", u"100"_s);
    QString error;
    QVERIFY2(writeXlsx(sourcePath, source, calculate(source), error), qPrintable(error));
    QVERIFY2(writeXlsx(destination, Workbook::blank(), {}, error), qPrintable(error));

    MainWindow window;
    window.resize(1050, 720);
    QVERIFY(window.openPath(destination));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *input = window.findChild<QLineEdit *>(u"formulaInput"_s);
    auto *tabs = window.findChild<QTabBar *>(u"ribbonTabs"_s);
    QVERIFY(editor && input && tabs);
    tabs->setCurrentIndex(3);
    auto *insert = static_cast<QToolButton *>(nullptr);
    auto *manage = static_cast<QToolButton *>(nullptr);
    for (auto *button : window.findChildren<QToolButton *>()) {
        if (button->text() == u"插入工作簿引用")
            insert = button;
        if (button->text() == u"工作簿链接")
            manage = button;
    }
    QVERIFY(insert && manage);
    const bool nativeDisabled = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto resetDialogs = qScopeGuard([&] { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDisabled); });
    const auto chooseFile = [&](const QString &path) {
        auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        dialog->setDirectory(directory.path());
        dialog->selectFile(path);
        QMetaObject::invokeMethod(dialog, "accept");
        if (dialog->isVisible())
            dialog->reject();
    };
    const auto chooseSource = [&](const QString &reference) {
        QTimer::singleShot(0, &window, [&] {
            chooseFile(sourcePath);
            QTimer::singleShot(0, &window, [&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                auto *preview = dialog->findChild<SpreadsheetEditor *>(u"workbookLinkSourcePreview"_s);
                preview->goTo(reference);
                dialog->accept();
            });
        });
        QTest::mouseClick(insert, Qt::LeftButton);
    };

    editor->goTo(u"C1"_s);
    chooseSource(u"A1:A2"_s);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"C1"), Value::numeric(10));
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"C2"), Value::numeric(20));
    QCOMPARE(editor->workbook().links.size(), 1);
    editor->goTo(u"D3"_s);
    input->setFocus();
    input->setText(u"=SUM()"_s);
    input->setCursorPosition(5);
    input->setModified(true);
    chooseSource(u"A1:A2"_s);
    QVERIFY(input->text().endsWith(u"年 报'!$A$1:$A$2)"));
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D3"), Value::numeric(30));

    editor->goTo(u"D4"_s);
    input->setText(u"='[年度 预算.xlsx]年 报'!$B$1"_s);
    input->setModified(true);
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D4"), Value::numeric(100));
    QCOMPARE(editor->workbook().links.size(), 1);

    const auto linkCommand = [&](QStringView label, const std::function<void()> &prepare = {}) {
        bool clicked = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            for (auto *button : dialog->findChildren<QPushButton *>()) {
                if (button->text() == label && button->isEnabled()) {
                    if (prepare)
                        prepare();
                    button->click();
                    clicked = true;
                    break;
                }
            }
            dialog->reject();
        });
        QTest::mouseClick(manage, Qt::LeftButton);
        return clicked;
    };

    enter(source, 0, u"A1", u"40"_s);
    QVERIFY2(writeXlsx(sourcePath, source, calculate(source), error), qPrintable(error));
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D3"), Value::numeric(30));
    QVERIFY(linkCommand(u"刷新全部"));
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D3"), Value::numeric(60));
    enter(source, 0, u"A1", u"75"_s);
    QVERIFY2(writeXlsx(alternate, source, calculate(source), error), qPrintable(error));
    QVERIFY(linkCommand(u"更改源", [&] { QTimer::singleShot(0, &window, [&] { chooseFile(alternate); }); }));
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D3"), Value::numeric(95));
    QCOMPARE(localWorkbookLinkPath(editor->workbook().links.first().target), alternate);
    editor->goTo(u"C5"_s);
    input->setText(u"='[年度 预算.xlsx]年 报'!$A$1"_s);
    input->setModified(true);
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(editor->workbook().links.size(), 2);
    QCOMPARE(editor->workbook().sheets.first().cell({4, 2}).formula, u"'[2]年 报'!$A$1"_s);
    QVERIFY(linkCommand(u"断开链接", [&] {
        QTimer::singleShot(0, &window, [] {
            auto *confirm = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            confirm->button(QMessageBox::Yes)->click();
        });
    }));
    QCOMPARE(editor->workbook().links.size(), 1);
    QVERIFY(editor->workbook().sheets.first().cell({2, 3}).formula.isEmpty());
    QCOMPARE(editor->workbook().sheets.first().cell({2, 3}).value, Value::numeric(95));
    QCOMPARE(editor->workbook().sheets.first().cell({4, 2}).formula, u"'[1]年 报'!$A$1"_s);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"C5"), Value::numeric(40));
    editor->history()->undo();
    QCOMPARE(editor->workbook().links.size(), 2);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D3"), Value::numeric(95));
}

void SpreadsheetTests::workbookModel()
{
    auto book = Workbook::blank();
    QCOMPARE(book.addSheet(u"数据 表"_s), 1);
    QCOMPARE(book.addSheet(u"汇总"_s), 2);
    QCOMPARE(book.addSheet(u"sheet1"_s), -1);
    QCOMPARE(book.addSheet(u"__so_editables"_s), -1);
    enter(book, 1, u"B2", u"9"_s);
    enter(book, 2, u"A1", u"='数据 表'!$B$2"_s);

    QVERIFY(!book.renameSheet(1, u"Sheet1"_s));
    QVERIFY(book.renameSheet(1, u" 月度'数据 "_s));
    QCOMPARE(book.sheets.at(2).cell({0, 0}).formula, u"'月度''数据'!$B$2"_s);
    QVERIFY(book.moveSheet(1, 0));
    QCOMPARE(book.active, 2);
    QVERIFY(book.moveSheet(2, 1));
    QCOMPARE(book.active, 1);
    QCOMPARE(result(book, calculate(book), 1, u"A1"), Value::numeric(9));

    QVERIFY(book.setSheetVisibility(0, Sheet::Hidden));
    QVERIFY(!book.setActiveSheet(0));
    QCOMPARE(book.active, 1);
    QVERIFY(book.deleteSheet(0));
    QCOMPARE(book.active, 0);
    QCOMPARE(book.sheets.at(0).name, u"汇总"_s);
    QCOMPARE(result(book, calculate(book), 0, u"A1"), Value::error(u"#REF!"_s));
    QVERIFY(book.setSheetVisibility(0, Sheet::Hidden));
    QCOMPARE(book.active, 1);
    QVERIFY(!book.setSheetVisibility(1, Sheet::Hidden));
    QVERIFY(!book.deleteSheet(1));

    book.protectedDocument = true;
    QCOMPARE(book.addSheet(), -1);
    QVERIFY(!book.renameSheet(1, u"已锁定"_s));
    QVERIFY(!book.moveSheet(0, 1));
    QVERIFY(!book.setSheetVisibility(0, Sheet::Visible));
    QCOMPARE(book.shiftSheet(1, Sheet::Axis::Row, 0, 1), Sheet::ShiftResult::ReadOnly);
}

void SpreadsheetTests::sheetModel()
{
    auto book = Workbook::blank();
    QCOMPARE(book.addSheet(u"汇总"_s), 1);
    auto &data = book.sheets[0];
    data.columnStyles.insert(1, book.registerStyle({.bold = true}));
    data.rowStyles.insert(4, book.registerStyle({.italic = true}));
    data.rowHeights.insert(4, 46);
    data.hiddenRows.insert(3);
    enter(book, 0, u"A2", u"15"_s);
    enter(book, 0, u"B3", u"已有内容"_s);
    enter(book, 0, u"C5", u"21"_s);
    enter(book, 1, u"A1", u"=Sheet1!$C$5"_s);
    const auto merge = Range::parse(u"A2:B4");
    QCOMPARE(data.mergeCells(merge), Sheet::MergeResult::Occupied);
    data.setCell({2, 1}, data.cell({3, 1}));
    QCOMPARE(data.mergeCells(merge), Sheet::MergeResult::Merged);
    QVERIFY(!data.addMerge(Range::parse(u"B4:C5")));
    QCOMPARE(data.anchor({3, 1}), (Address{1, 0}));

    const auto snapshot = book;
    QCOMPARE(book.shiftSheet(0, Sheet::Axis::Row, 1, -1), Sheet::ShiftResult::Changed);
    const auto &shifted = book.sheets.at(0);
    QCOMPARE(shifted.merges().first().name(), u"A2:B3"_s);
    QCOMPARE(shifted.cell({1, 0}).value, Value::numeric(15));
    QCOMPARE(shifted.cell({3, 2}).value, Value::numeric(21));
    QCOMPARE(shifted.rowHeights.value(3), 46);
    QCOMPARE(shifted.rowStyles.value(3), snapshot.sheets.at(0).rowStyles.value(4));
    QVERIFY(shifted.hiddenRows.contains(2));
    QCOMPARE(book.sheets.at(1).cell({0, 0}).formula, u"Sheet1!$C$4"_s);
    QCOMPARE(result(book, calculate(book), 1, u"A1"), Value::numeric(21));
    QCOMPARE(snapshot.sheets.at(0).merges().first(), merge);
    QCOMPARE(snapshot.sheets.at(1).cell({0, 0}).formula, u"Sheet1!$C$5"_s);

    book.sheets[0].setCell({0, MaxColumns - 1}, Cell{.style = 1});
    const auto beforeOverflow = book.sheets.at(0).cells();
    QCOMPARE(book.shiftSheet(0, Sheet::Axis::Column, 0, 1), Sheet::ShiftResult::WouldOverflow);
    QCOMPARE(book.sheets.at(0).cells(), beforeOverflow);
    QCOMPARE(book.sheets[0].setHidden(Sheet::Axis::Column, 0, 0, false), Sheet::VisibilityResult::Unchanged);
    QCOMPARE(book.sheets[0].setHidden(Sheet::Axis::Column, 0, MaxColumns - 1, true),
             Sheet::VisibilityResult::WouldHideAll);
    QVERIFY(book.sheets[0].unmerge(Range::parse(u"B3")));

    QList<Address> found;
    forEachCell(book.sheets.at(0), Range::parse(u"C1:C10"), [&](Address at, const Cell &) { found.append(at); });
    QCOMPARE(found, QList<Address>({{3, 2}}));
}

void SpreadsheetTests::typedCellInput()
{
    auto book = Workbook::blank();
    const auto percent = inputCell(book, {}, u"12.5%"_s);
    QCOMPARE(percent.value, Value::numeric(0.125));
    QCOMPARE(book.style(percent.style).numberFormat, u"0.0%"_s);
    QCOMPARE(cellInputText(book, percent), u"12.5%"_s);
    QCOMPARE(inputCell(book, percent, u"25"_s).value, Value::numeric(0.25));

    const auto money = inputCell(book, {}, u"¥1,280.50"_s);
    QCOMPARE(money.value, Value::numeric(1280.5));
    QCOMPARE(displayValue(money.value, book.style(money.style), false), u"¥1,280.50"_s);
    QCOMPARE(inputCell(book, {}, u"¥12,80"_s).value, Value::string(u"¥12,80"_s));
    QCOMPARE(inputCell(book, {}, u"'00123"_s).value, Value::string(u"00123"_s));

    const auto date = inputCell(book, {}, u"1900年3月1日"_s);
    QCOMPARE(date.value, Value::numeric(61));
    QCOMPARE(cellInputText(book, date), u"1900-03-01"_s);
    QCOMPARE(inputCell(book, {}, u"1900-02-29"_s).value, Value::numeric(60));
    QCOMPARE(inputCell(book, {}, u"2025-02-29"_s).value, Value::string(u"2025-02-29"_s));
    book.date1904 = true;
    const auto dateTime = inputCell(book, {}, u"1904/1/1 12:00"_s);
    QCOMPARE(dateTime.value, Value::numeric(0.5));
    QCOMPARE(displayValue(dateTime.value, book.style(dateTime.style), true), u"1904-01-01 12:00"_s);
    QCOMPARE(cellInputText(book, dateTime), u"1904-01-01 12:00:00"_s);
    QCOMPARE(inputCell(book, {}, u"12:00"_s).value, Value::numeric(0.5));

    const auto rawFormula = inputCell(book, {}, u"=A1+B1"_s, CellInputSource::Csv);
    QVERIFY(rawFormula.formula.isEmpty());
    QCOMPARE(rawFormula.value, Value::string(u"=A1+B1"_s));
    QCOMPARE(inputCell(book, {}, u"'00123"_s, CellInputSource::Csv).value, Value::string(u"'00123"_s));
    QCOMPARE(inputCell(book, {}, u"2026-12-04"_s, CellInputSource::Csv).value, Value::string(u"2026-12-04"_s));
}

void SpreadsheetTests::delimitedText()
{
    const TextRows expected{{u"甲,乙"_s, u"有\"引号\""_s}, {u"第一行\n第二行"_s, u""_s}};
    TextRows decoded;
    QString error;
    QVERIFY2(parseDelimited(writeDelimited(expected, u','), u',', decoded, error), qPrintable(error));
    QCOMPARE(decoded, expected);
    QVERIFY(!parseDelimited(u"\"未关闭"_s, u',', decoded, error));
}

void SpreadsheetTests::saveCsvInOriginalFormat()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(u"原始报表.csv"_s);
    const auto original = u"sep=;\r\n编号;金额;备注;\r\n00123;2.50;\"中文\r\n含;\"\"引号\"\"\";\r\n12345678901234567890;3;=literal;\r\n"_s;
    QStringEncoder encoder(QStringConverter::Utf16LE, QStringConverter::Flag::WriteBom);
    const QByteArray bytes = encoder(original);
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }
    Workbook book;
    CsvSource source;
    QString error;
    QVERIFY2(readCsv(path, book, error, nullptr, &source), qPrintable(error));
    QCOMPARE(source.delimiter, u';');
    QCOMPARE(source.newline, u"\r\n"_s);
    QCOMPARE(source.encoding, QStringConverter::Utf16LE);
    QVERIFY(source.bom);
    QCOMPARE(book.sheets.first().cell({1, 0}).value, Value::string(u"00123"_s));
    QCOMPARE(book.sheets.first().cell({2, 0}).value, Value::string(u"12345678901234567890"_s));
    QCOMPARE(book.sheets.first().cell({2, 2}).value, Value::string(u"=literal"_s));
    QCOMPARE(book.sheets.first().cell({1, 2}).value, Value::string(u"中文\r\n含;\"引号\""_s));

    CsvSource untouched;
    QVERIFY2(writeCsv(path, book, calculate(book), source, true, untouched, error), qPrintable(error));
    QCOMPARE(untouched.bytes, bytes);

    auto cleared = book;
    auto textCell = cleared.sheets.first().cell({1, 0});
    QVERIFY(textCell.style > 0);
    textCell.value = {};
    cleared.sheets.first().setCell({1, 0}, textCell);
    QCOMPARE(cleared.sheets.first().cell({1, 0}).style, textCell.style);
    const auto clearedPath = dir.filePath(u"cleared.csv"_s);
    CsvSource clearedSource;
    QVERIFY2(writeCsv(clearedPath, cleared, calculate(cleared), source, false, clearedSource, error), qPrintable(error));
    Workbook clearedCopy;
    QVERIFY2(readCsv(clearedPath, clearedCopy, error), qPrintable(error));
    QVERIFY(!clearedCopy.sheets.first().cell({1, 0}).hasContent());
    QCOMPARE(clearedCopy.sheets.first().cell({1, 1}).value, Value::numeric(2.5));

    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.openPath(path));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(editor && view && formula);
    view->selectRange(Range::parse(u"B3"));
    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "=B2*2");
    QTest::keyClick(formula, Qt::Key_Return);
    QVERIFY(!editor->history()->isClean());
    QAction *save = nullptr;
    for (auto *action : window.findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence::Save) {
            save = action;
            break;
        }
    }
    QVERIFY(save);
    bool dialog = false;
    QTimer rejectUnexpected;
    connect(&rejectUnexpected, &QTimer::timeout, &window, [&] {
        if (auto *popup = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            dialog = true;
            popup->reject();
        }
    });
    rejectUnexpected.start(1);
    save->trigger();
    rejectUnexpected.stop();
    QVERIFY(!dialog);
    QVERIFY(editor->history()->isClean());

    CsvSource edited;
    Workbook reopened;
    QVERIFY2(readCsv(path, reopened, error, nullptr, &edited), qPrintable(error));
    QVERIFY(edited.bytes.startsWith(QByteArray::fromHex("fffe")));
    QStringDecoder decoder(QStringConverter::Utf16LE);
    const auto output = QString(decoder(edited.bytes));
    QVERIFY(output.startsWith(u"sep=;\r\n"));
    QVERIFY(output.contains(u"00123;2.50;"));
    QVERIFY(output.contains(u"12345678901234567890;5;=literal;\r\n"));
    QCOMPARE(reopened.sheets.first().cell({2, 1}).value, Value::numeric(5));
    QVERIFY(reopened.sheets.first().cell({2, 1}).formula.isEmpty());

    enter(book, 0, u"B3", u"9"_s);
    QVERIFY(!writeCsv(path, book, calculate(book), source, true, untouched, error));
    QVERIFY(error.contains(u"其他程序"));
    QFile verify(path);
    QVERIFY(verify.open(QIODevice::ReadOnly));
    QCOMPARE(verify.readAll(), edited.bytes);

    const auto malformed = dir.filePath(u"broken.csv"_s);
    QFile broken(malformed);
    QVERIFY(broken.open(QIODevice::WriteOnly));
    QCOMPARE(broken.write("\"a\"x,b"), qsizetype(6));
    broken.close();
    QVERIFY(!readCsv(malformed, reopened, error));

    const auto inferred = dir.filePath(u"decimal-comma.csv"_s);
    QFile localeFile(inferred);
    QVERIFY(localeFile.open(QIODevice::WriteOnly));
    const QByteArray localeCsv("Code;Price\n0012;1,25\n0013;2,50\n");
    QCOMPARE(localeFile.write(localeCsv), localeCsv.size());
    localeFile.close();
    QVERIFY2(readCsv(inferred, reopened, error, nullptr, &edited), qPrintable(error));
    QCOMPARE(edited.delimiter, u';');
    QCOMPARE(reopened.sheets.first().cell({2, 0}).value, Value::string(u"0013"_s));
    QCOMPARE(reopened.sheets.first().cell({2, 1}).value, Value::string(u"2,50"_s));
}

void SpreadsheetTests::importLegacyXls()
{
    // These synthetic BIFF8 samples are also used by the OwlOffice Web importer.
    const auto fixture = QFINDTESTDATA("fixtures/legacy-workbook.xls");
    const auto chartFixture = QFINDTESTDATA("fixtures/legacy-charts.xls");
    QVERIFY(!fixture.isEmpty() && !chartFixture.isEmpty());
    QString error;
    Workbook book;
    QVERIFY2(readXls(fixture, book, error), qPrintable(error));
    QCOMPARE(book.sheets.size(), 2);
    const auto &sheet = book.sheets.first();
    QCOMPARE(sheet.name, u"销售数据"_s);
    QCOMPARE(sheet.cell({0, 0}).value, Value::string(u"中文销售报表"_s));
    QCOMPARE(sheet.cell({1, 0}).value, Value::string(u"00123"_s));
    QCOMPARE(book.style(sheet.cell({0, 0}).style).pointSize, 16.0);
    QVERIFY(book.style(sheet.cell({0, 0}).style).bold);
    QCOMPARE(book.style(sheet.cell({0, 0}).style).background, QColor(u"#ccccff"_s));
    QCOMPARE(sheet.merges().value(0), Range::parse(u"A1:B1"));
    QCOMPARE(sheet.rowHeights.value(1), 36);
    QVERIFY(sheet.hiddenRows.contains(2));
    QVERIFY(sheet.hiddenColumns.contains(2));
    QCOMPARE(sheet.cell({1, 3}).note, u"这是一条中文备注"_s);
    QCOMPARE(sheet.validations.value(0).first, u"\"完成,待办\""_s);
    QCOMPARE(result(book, calculate(book), 0, u"C2"), Value::numeric(500.25));
    QVERIFY(book.compatibility.contains(uiText(u"单元格超链接")));

    Workbook charts;
    QVERIFY2(readXls(chartFixture, charts, error), qPrintable(error));
    QVERIFY(charts.compatibility.contains(uiText(u"旧版图表和绘图对象")));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto originalPath = dir.filePath(u"旧版报表.xls"_s);
    const auto exportedPath = dir.filePath(u"改后报表.xlsx"_s);
    QVERIFY(QFile::copy(fixture, originalPath));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.openPath(originalPath));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(editor && view && formula);
    view->selectRange(Range::parse(u"B2"));
    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "490.25");
    QTest::keyClick(formula, Qt::Key_Return);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"C2"), Value::numeric(510.25));
    QVERIFY(!editor->history()->isClean());

    QAction *save = nullptr;
    for (auto *action : window.findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence::Save) {
            save = action;
            break;
        }
    }
    QVERIFY(save);
    const auto previous = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([&] { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previous); });
    bool warningShown = false;
    bool saveDialogShown = false;
    QTimer handleDialogs;
    connect(&handleDialogs, &QTimer::timeout, &window, [&] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            for (auto *button : message->buttons()) {
                if (message->buttonRole(button) == QMessageBox::AcceptRole) {
                    warningShown = true;
                    button->click();
                    return;
                }
            }
            message->reject();
        } else if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            saveDialogShown = true;
            dialog->setDirectory(dir.path());
            dialog->selectFile(exportedPath);
            static_cast<QDialog *>(dialog)->accept();
        }
    });
    handleDialogs.start(5);
    save->trigger();
    handleDialogs.stop();
    QVERIFY(warningShown && saveDialogShown);
    QVERIFY(editor->history()->isClean());
    QFile original(originalPath);
    QFile originalFixture(fixture);
    QVERIFY(original.open(QIODevice::ReadOnly) && originalFixture.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), originalFixture.readAll());
    Workbook reopened;
    QVERIFY2(readXlsx(exportedPath, reopened, error), qPrintable(error));
    QCOMPARE(result(reopened, calculate(reopened), 0, u"C2"), Value::numeric(510.25));
    QCOMPARE(reopened.sheets.first().cell({1, 3}).note, u"这是一条中文备注"_s);
    QCOMPARE(reopened.sheets.first().validations.value(0).first, u"\"完成,待办\""_s);

    const auto brokenPath = dir.filePath(u"broken.xls"_s);
    QFile broken(brokenPath);
    QVERIFY(broken.open(QIODevice::WriteOnly));
    originalFixture.seek(0);
    QCOMPARE(broken.write(originalFixture.read(520)), qsizetype(520));
    broken.close();
    QVERIFY(!readXls(brokenPath, reopened, error));
    QCOMPARE(result(reopened, calculate(reopened), 0, u"C2"), Value::numeric(510.25));
}

void SpreadsheetTests::cancelWorkbookOpen()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QFile large(folder.filePath(u"large.csv"_s));
    QVERIFY(large.open(QIODevice::WriteOnly));
    const auto record = QByteArray("123,456,789,123,456,") + QByteArray(240, 'x') + '\n';
    const auto data = record.repeated(160'000);
    QCOMPARE(large.write(data), data.size());
    large.close();

    MainWindow window;
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    QVERIFY(editor && view);
    auto book = Workbook::blank();
    book.sheets[0].setCell({0, 0}, Cell{.value = Value::numeric(42)});
    editor->setWorkbook(std::move(book));
    const auto selected = Range::parse(u"C3:D4");
    view->selectRange(selected);
    editor->history()->push(new QUndoCommand);
    bool visibleAndEnabled = false;
    bool showedProgress = false;
    QTimer cancel;
    connect(&cancel, &QTimer::timeout, &window, [&] {
        if (auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            if (auto *discard = prompt->button(QMessageBox::Discard))
                discard->click();
            return;
        }
        auto *dialog = window.findChild<QDialog *>(u"workbookLoadDialog"_s);
        if (dialog && dialog->isVisible()) {
            visibleAndEnabled = dialog->isEnabled();
            const auto *stage = dialog->findChild<QLabel *>(u"workbookLoadStage"_s);
            const auto *bar = dialog->findChild<QProgressBar *>(u"workbookLoadProgress"_s);
            showedProgress = stage && !stage->text().isEmpty() && bar && bar->maximum() == 100 && bar->value() >= 0;
            QTest::keyClick(dialog, Qt::Key_Escape);
            cancel.stop();
        }
    });
    cancel.start(10);
    QVERIFY(!window.openPath(large.fileName()));
    QVERIFY(visibleAndEnabled && showedProgress);
    QCOMPARE(view->selectedRange(), selected);
    QCOMPARE(editor->workbook().sheets.at(0).cell({0, 0}).value.number, 42.0);
    QVERIFY(!editor->history()->isClean());

    const auto small = folder.filePath(u"small.xlsx"_s);
    auto replacement = Workbook::blank();
    replacement.sheets[0].setCell({0, 0}, Cell{.value = Value::numeric(5)});
    replacement.sheets[0].setCell({0, 1}, Cell{.formula = u"A1+2"_s});
    QString error;
    QVERIFY2(writeXlsx(small, replacement, calculate(replacement), error), qPrintable(error));
    editor->history()->setClean();
    QVERIFY(window.openPath(small));
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QApplication::processEvents();
    QCOMPARE(editor->workbook().filePath, small);
    QCOMPARE(calculatedValue(editor->workbook().sheets.at(0).cell({0, 1}), editor->results(), 0, {0, 1}).number, 7.0);
}

void SpreadsheetTests::filterLargeValueList()
{
    SpreadsheetEditor editor;
    editor.show();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    auto *view = editor.findChild<SheetView *>();
    QVERIFY(view);
    constexpr int LastRow = 12'001;
    auto book = Workbook::blank();
    auto &sheet = book.sheets.first();
    constexpr int LastColumn = 16;
    const Range data{{0, 0}, {LastRow, LastColumn}};
    for (int column = 0; column <= LastColumn; ++column)
        sheet.setCell({0, column}, Cell{.value = Value::string(columnName(column))});
    sheet.hiddenRows.insert(2);
    sheet.rowHeights[LastRow] = 44;
    for (int row = 1; row <= LastRow; ++row)
        sheet.setCell({row, 0}, Cell{.value = Value::numeric(row)});
    editor.setWorkbook(book);
    view->selectRange(Range::parse(u"A1"));

    bool found = false;
    bool listedLargeColumn = false;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        const auto *items = dialog->findChild<QListView *>(u"filterValues"_s);
        auto *search = dialog->findChild<QLineEdit *>();
        auto *all = dialog->findChild<QCheckBox *>();
        if (!items || !search || !all) {
            dialog->reject();
            return;
        }
        listedLargeColumn = items->model()->rowCount() == LastRow;
        search->setText(QString::number(LastRow));
        found = items->model()->rowCount() == 1 && items->model()->index(0, 0).data().toString() == QString::number(LastRow);
        all->click();
        dialog->accept();
    });
    editor.filterSelection();
    QVERIFY(listedLargeColumn && found);
    QCOMPARE(editor.workbook().sheets.first().filter.range, data);
    QVERIFY(view->isRowHidden(LastRow));
    QVERIFY(view->isRowHidden(2));
    QVERIFY(!view->isRowHidden(LastRow - 1));
    QCOMPARE(editor.history()->count(), 2);

    const Range selected{{3, 1}, {5, 2}};
    view->selectRange(selected);
    editor.history()->undo();
    QCOMPARE(view->selectedRange(), selected);
    QVERIFY(!view->isRowHidden(LastRow));
    QVERIFY(view->isRowHidden(2));
    QCOMPARE(view->rowHeight(LastRow), 44);
    editor.history()->redo();
    QVERIFY(view->isRowHidden(LastRow));
    editor.clearFilter();
    QVERIFY(!view->isRowHidden(LastRow));
    QVERIFY(view->isRowHidden(2));
    QCOMPARE(view->rowHeight(LastRow), 44);
}

void SpreadsheetTests::conditionalRuleManagerRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto book = Workbook::blank();
    enter(book, 0, u"B2", u"5"_s);
    enter(book, 0, u"B3", u"1"_s);
    enter(book, 0, u"A3", u"1"_s);
    auto &sheet = book.sheets.first();
    const auto area = Range::parse(u"A2:A4");
    const auto highlight = QColor(u"#fce0e4"_s);
    const auto alternate = QColor(u"#fff099"_s);
    sheet.conditionalFormats = {
        {.range = area, .kind = ConditionalFormat::Kind::Equal, .first = 1, .fill = alternate},
        {.range = Range::parse(u"F1"), .kind = ConditionalFormat::Kind::Greater, .first = 12},
    };

    SpreadsheetEditor editor;
    editor.setWorkbook(book);
    auto *view = editor.findChild<SheetView *>();
    auto *model = editor.findChild<SheetModel *>();
    QVERIFY(view && model);
    view->selectRange(area);
    bool edited = false;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *type = dialog->findChild<QComboBox *>(u"conditionalType"_s);
        auto *formula = dialog->findChild<QLineEdit *>(u"conditionalOperand"_s);
        auto *stop = dialog->findChild<QCheckBox *>(u"conditionalStop"_s);
        if (!type || !formula || !stop) {
            dialog->reject();
            return;
        }
        edited = true;
        type->setCurrentText(uiText(u"使用公式"));
        formula->setText(u"=$B2>3"_s);
        stop->setChecked(true);
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    editor.newCondition();
    QVERIFY(edited);
    QCOMPARE(editor.workbook().sheets.first().conditionalFormats.size(), 3);
    QCOMPARE(model->displayStyle({1, 0}).background, highlight);
    QCOMPARE(model->displayStyle({2, 0}).background, alternate);

    bool scoped = false;
    bool reordered = false;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *list = dialog->findChild<QListWidget *>(u"conditionalRules"_s);
        auto *scope = dialog->findChild<QComboBox *>(u"conditionalScope"_s);
        if (!list || !scope) {
            dialog->reject();
            return;
        }
        scoped = list->count() == 2;
        scope->setCurrentIndex(1);
        for (auto *button : dialog->findChildren<QPushButton *>()) {
            if (button->text() == uiText(u"下移") && button->isEnabled()) {
                button->click();
                reordered = list->count() == 3 && list->currentRow() == 1;
                break;
            }
        }
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    editor.manageConditions();
    QVERIFY(scoped && reordered);
    QCOMPARE(editor.workbook().sheets.first().conditionalFormats.first().kind, ConditionalFormat::Kind::Equal);
    editor.history()->undo();

    const auto path = dir.filePath(u"conditional.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, editor.workbook(), editor.results(), error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY(reopened.compatibility.isEmpty());
    const auto &saved = reopened.sheets.first().conditionalFormats.first();
    QCOMPARE(saved.kind, ConditionalFormat::Kind::Expression);
    QCOMPARE(saved.range, area);
    QCOMPARE(saved.formula, u"$B2>3"_s);
    QVERIFY(saved.stopIfTrue);
    editor.setWorkbook(reopened);
    QCOMPARE(model->displayStyle({1, 0}).background, highlight);
    QCOMPARE(model->displayStyle({2, 0}).background, alternate);

    QCOMPARE(reopened.shiftSheet(0, Sheet::Axis::Row, 0, 1), Sheet::ShiftResult::Changed);
    QCOMPARE(reopened.sheets.first().conditionalFormats.first().range, Range::parse(u"A3:A5"));
    QCOMPARE(reopened.sheets.first().conditionalFormats.first().formula, u"$B3>3"_s);
    QCOMPARE(reopened.shiftSheet(0, Sheet::Axis::Row, 2, -1), Sheet::ShiftResult::Changed);
    QCOMPARE(reopened.sheets.first().conditionalFormats.first().range, Range::parse(u"A3:A4"));
    QCOMPARE(reopened.sheets.first().conditionalFormats.first().formula, u"$B3>3"_s);

    auto priority = book;
    auto &rules = priority.sheets.first().conditionalFormats;
    auto lower = rules.first();
    lower.foreground = QColor(u"#123456"_s);
    auto upper = lower;
    upper.fill = highlight;
    upper.foreground = QColor{};
    upper.stopIfTrue = true;
    rules = {upper, lower};
    editor.setWorkbook(priority);
    QCOMPARE(model->displayStyle({2, 0}).background, highlight);
    QVERIFY(!model->displayStyle({2, 0}).foreground.isValid());
    rules.first().stopIfTrue = false;
    editor.setWorkbook(priority);
    QCOMPARE(model->displayStyle({2, 0}).foreground, lower.foreground);
}

void SpreadsheetTests::typedFiltersRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto book = Workbook::blank();
    book.date1904 = true;
    auto &sheet = book.sheets.first();
    sheet.filter.range = Range::parse(u"A1:B7");
    const int style = book.registerStyle(CellStyle{.numberFormat = u"yyyy-mm-dd hh:mm"_s});
    const auto march = *excelDateSerial(QDate(2025, 3, 1), true);
    const auto april = *excelDateSerial(QDate(2025, 4, 1), true);
    sheet.setCell({1, 0}, Cell{.value = Value::numeric(0.25)});
    sheet.setCell({2, 0}, Cell{.value = Value::numeric(0.75)});
    sheet.setCell({3, 0}, Cell{.value = Value::string(u"0.75"_s)});
    sheet.setCell({4, 0}, Cell{.value = Value::numeric(0.9)});
    sheet.setCell({5, 0}, Cell{.value = Value::numeric(0.65)});
    sheet.setCell({6, 0}, Cell{.value = Value::numeric(0.65)});
    for (const auto &[row, date] : {std::pair{1, march}, {2, april - 0.25}, {3, march + 9}, {4, april}, {5, march}})
        sheet.setCell({row, 1}, Cell{.value = Value::numeric(date), .style = style});
    const auto path = dir.filePath(u"custom-filters.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    MainWindow window;
    QVERIFY(window.openPath(path));
    auto *widget = window.findChild<SpreadsheetEditor *>();
    QVERIFY(widget);
    auto &editor = *widget;
    const auto configure = [&](int column, int mode, const QString &operation, const QString &first, const QString &second = {}) {
        bool applied = false;
        QTimer::singleShot(0, &editor, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *type = dialog->findChild<QComboBox *>(u"filterMode"_s);
            auto *op = dialog->findChild<QComboBox *>(u"filterOperator1"_s);
            auto *left = dialog->findChild<QLineEdit *>(u"filterOperand1"_s);
            auto *right = dialog->findChild<QLineEdit *>(u"filterOperand2"_s);
            if (!type || !op || !left || !right) {
                dialog->reject();
                return;
            }
            type->setCurrentIndex(mode);
            const int index = op->findData(operation);
            if (index < 0) {
                dialog->reject();
                return;
            }
            op->setCurrentIndex(index);
            left->setText(first);
            right->setText(second);
            applied = true;
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        editor.filterConditions(column);
        return applied;
    };
    QVERIFY(configure(0, 1, u"greaterThanOrEqual"_s, u"50%"_s));
    QVERIFY(configure(1, 2, u"between"_s, u"2025-03-01"_s, u"2025-03-31"_s));
    const QSet<int> expected{1, 3, 4, 6};
    const auto verify = [&](const Workbook &candidate) {
        QCOMPARE(filteredRows(candidate.sheets.first(), calculate(candidate), 0, {}, candidate.date1904), expected);
    };
    verify(editor.workbook());
    QAction *save = nullptr;
    for (auto *action : window.findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence::Save)
            save = action;
    }
    QVERIFY(save && !editor.history()->isClean());
    bool unexpectedDialog = false;
    QTimer rejectUnexpected;
    connect(&rejectUnexpected, &QTimer::timeout, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            unexpectedDialog = true;
            dialog->reject();
        }
    });
    rejectUnexpected.start(1);
    save->trigger();
    rejectUnexpected.stop();
    QVERIFY(editor.history()->isClean() && !unexpectedDialog);
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY(reopened.compatibility.isEmpty());
    QCOMPARE(reopened.sheets.first().filter, editor.workbook().sheets.first().filter);
    verify(reopened);

    QVERIFY(configure(1, 2, u"equal"_s, u"2025-03"_s));
    QCOMPARE(editor.workbook().sheets.first().filter.conditions.value(1).criteria.size(), 2);
    verify(editor.workbook());
    auto groupedBook = editor.workbook();
    auto &groupFilter = groupedBook.sheets.first().filter;
    groupFilter.clearColumn(1);
    groupFilter.dates[1] = {{2025, 3, 0}};
    const auto grouped = dir.filePath(u"date-group.xlsx"_s);
    QVERIFY2(writeXlsx(grouped, groupedBook, calculate(groupedBook), error), qPrintable(error));
    QVERIFY2(readXlsx(grouped, reopened, error), qPrintable(error));
    QVERIFY(reopened.compatibility.isEmpty());
    QCOMPARE(reopened.sheets.first().filter.dates.value(1), (QList<DateFilterGroup>{{2025, 3, 0}}));
    verify(reopened);
    QCOMPARE(reopened.shiftSheet(0, Sheet::Axis::Column, 0, 1), Sheet::ShiftResult::Changed);
    QVERIFY(reopened.sheets.first().filter.dates.contains(2));
}

void SpreadsheetTests::validationMessagesRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SpreadsheetEditor editor;
    auto *view = editor.findChild<SheetView *>();
    auto *prompt = editor.findChild<QLabel *>(u"validationPrompt"_s);
    QVERIFY(view && prompt);
    const auto area = Range::parse(u"B2:B3");
    view->selectRange(area);
    const auto title = u"填写状态"_s;
    const auto body = u"请选择以下状态。\n保留文本 _x000A_。"_s;
    const auto warning = u"请确认你输入的状态。\n仍要使用时可以继续。"_s;
    bool configured = false;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *type = dialog->findChild<QComboBox *>(u"validationType"_s);
        auto *enable = dialog->findChild<QCheckBox *>(u"validationShowPrompt"_s);
        if (!type || !enable) {
            dialog->reject();
            return;
        }
        type->setCurrentIndex(type->findData(u"list"_s));
        dialog->findChild<QLineEdit *>(u"validationFirst"_s)->setText(u"完成,待办"_s);
        enable->setChecked(true);
        dialog->findChild<QLineEdit *>(u"validationPromptTitle"_s)->setText(title);
        dialog->findChild<QPlainTextEdit *>(u"validationPromptText"_s)->setPlainText(body);
        auto *alert = dialog->findChild<QComboBox *>(u"validationAlertStyle"_s);
        alert->setCurrentIndex(alert->findData(u"warning"_s));
        dialog->findChild<QLineEdit *>(u"validationErrorTitle"_s)->setText(u"状态不在列表"_s);
        dialog->findChild<QPlainTextEdit *>(u"validationErrorText"_s)->setPlainText(warning);
        configured = true;
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    editor.dataValidationDialog();
    QVERIFY(configured);
    QVERIFY(!prompt->isHidden());
    QCOMPARE(prompt->text(), title + u'\n' + body);
    QString error;
    const auto path = dir.filePath(u"validation.xlsx"_s);
    QVERIFY2(writeXlsx(path, editor.workbook(), editor.results(), error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QCOMPARE(reopened.sheets.first().validations, editor.workbook().sheets.first().validations);
    editor.setWorkbook(reopened);
    QVERIFY(prompt->isHidden());
    view->selectRange(Range::parse(u"B3"));
    QVERIFY(!prompt->isHidden());
    QCOMPARE(prompt->text(), title + u'\n' + body);
    auto *formula = editor.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(formula);
    formula->setText(u"自由值"_s);
    formula->setModified(true);
    bool warned = false;
    QTimer::singleShot(0, &editor, [&] {
        if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            warned = dialog->text().startsWith(u"状态不在列表") && dialog->text().contains(warning);
            dialog->button(QMessageBox::Yes)->click();
        }
    });
    QVERIFY(editor.finishEditing(true));
    QVERIFY(warned);
    QCOMPARE(editor.workbook().sheets.first().cell({2, 1}).value, Value::string(u"自由值"_s));

    auto disabled = editor.workbook();
    disabled.sheets.first().validations.first().showPrompt = false;
    QVERIFY2(writeXlsx(path, disabled, calculate(disabled), error), qPrintable(error));
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    editor.setWorkbook(reopened);
    view->selectRange(area);
    QVERIFY(prompt->isHidden());
    QCOMPARE(reopened.sheets.first().validations.first().prompt, body);
}

void SpreadsheetTests::saveValidatesPendingInput()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(u"validated.xlsx"_s);
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"2"_s);
    book.sheets.first().validations = {
        {.range = Range::parse(u"A1"), .type = u"whole"_s, .first = u"1"_s, .second = u"20"_s,
         .errorStyle = u"stop"_s, .showError = true},
    };
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.openPath(path));
    auto *grid = window.findChild<SheetView *>();
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
    auto *modified = window.findChild<QLabel *>(u"unsavedChanges"_s);
    QAction *save = nullptr;
    QAction *newBook = nullptr;
    for (auto *action : window.findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence::Save)
            save = action;
        if (action->shortcut() == QKeySequence::New)
            newBook = action;
    }
    QVERIFY(grid && editor && formula && modified && save && newBook);
    QVERIFY(modified->isHidden() && !window.isWindowModified());

    bool closeBlocked = false;
    bool openBlocked = false;
    int alerts = 0;
    QTimer dismiss;
    connect(&dismiss, &QTimer::timeout, &window, [&] {
        auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        dismiss.stop();
        ++alerts;
        closeBlocked = !window.close();
        openBlocked = !window.openPath(path);
        dialog->reject();
    });

    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "99");
    QTRY_VERIFY(window.isWindowModified() && !modified->isHidden());
    QVERIFY(editor->history()->isClean());
    dismiss.start(5);
    save->trigger();
    dismiss.stop();
    QCOMPARE(alerts, 1);
    QVERIFY(closeBlocked && openBlocked && window.isVisible());
    QCOMPARE(formula->text(), u"99"_s);
    QVERIFY(formula->isModified() && !modified->isHidden());
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QCOMPARE(reopened.sheets.first().cell({0, 0}).value, Value::numeric(2));
    QToolButton *cancelInput = nullptr;
    for (auto *button : window.findChildren<QToolButton *>()) {
        if (button->accessibleName() == uiText(u"取消输入"))
            cancelInput = button;
    }
    QVERIFY(cancelInput);
    cancelInput->click();
    QTRY_VERIFY(modified->isHidden() && !window.isWindowModified());

    grid->editCurrentCell();
    auto *inlineEdit = grid->findChild<QLineEdit *>(u"cellEdit"_s);
    QVERIFY(inlineEdit);
    inlineEdit->selectAll();
    QTest::keyClicks(inlineEdit, "70");
    QTRY_VERIFY(window.isWindowModified() && !modified->isHidden());
    dismiss.start(5);
    newBook->trigger();
    dismiss.stop();
    QCOMPARE(alerts, 2);
    QVERIFY(inlineEdit->isVisible());
    QCOMPARE(inlineEdit->text(), u"70"_s);
    QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value, Value::numeric(2));

    inlineEdit->selectAll();
    QTest::keyClicks(inlineEdit, "7");
    save->trigger();
    QVERIFY(editor->history()->isClean());
    QTRY_VERIFY(!window.isWindowModified() && modified->isHidden());
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QCOMPARE(reopened.sheets.first().cell({0, 0}).value, Value::numeric(7));

    editor->history()->undo();
    QVERIFY(window.isWindowModified());
    editor->history()->redo();
    QVERIFY(!window.isWindowModified());
}

void SpreadsheetTests::preserveUnsavedChangesOnFailedSave()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(u"input.csv"_s);
    const auto copy = dir.filePath(u"recovered.csv"_s);
    const auto writeInput = [&](const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    QVERIFY(writeInput("2,original\n"));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.openPath(path));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
    auto *modified = window.findChild<QLabel *>(u"unsavedChanges"_s);
    QAction *saveAs = nullptr;
    for (auto *action : window.findChildren<QAction *>()) {
        if (action->shortcut() == QKeySequence::SaveAs)
            saveAs = action;
    }
    QVERIFY(editor && formula && modified && saveAs);
    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "42");
    QVERIFY(writeInput("8,external\n"));

    const bool nativeDialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([&] { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs); });
    auto choice = QMessageBox::Cancel;
    bool promptSeen = false;
    bool conflictSeen = false;
    bool exportCopy = false;
    QTimer dialogs;
    connect(&dialogs, &QTimer::timeout, &window, [&] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            if (auto *button = message->button(choice); button && message->button(QMessageBox::Discard)) {
                promptSeen = message->text().contains(u"input.csv");
                button->click();
            } else {
                conflictSeen = message->text().contains(u"其他程序");
                message->reject();
            }
        } else if (auto *file = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            if (exportCopy) {
                file->selectFile(copy);
                static_cast<QDialog *>(file)->accept();
            } else {
                file->reject();
            }
        }
    });
    dialogs.start(5);
    QVERIFY(!window.close());
    QVERIFY(promptSeen && !conflictSeen && window.isVisible() && window.isWindowModified());
    QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value, Value::numeric(42));

    choice = QMessageBox::Save;
    QVERIFY(!window.close());
    QVERIFY(conflictSeen && window.isVisible() && !modified->isHidden());
    QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value, Value::numeric(42));
    QFile original(path);
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("8,external\n"));

    saveAs->trigger(); // Cancelling Save As preserves the edit and its dirty state.
    QVERIFY(window.isWindowModified());
    exportCopy = true;
    saveAs->trigger();
    dialogs.stop();
    QFile recovered(copy);
    QVERIFY(recovered.open(QIODevice::ReadOnly));
    QCOMPARE(recovered.readAll(), QByteArray("42,original\n"));
    QVERIFY(editor->history()->isClean() && !window.isWindowModified() && modified->isHidden());
    QVERIFY(window.close());
}

void SpreadsheetTests::directionalFillAndFilteredRows()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    QVERIFY(editor && view);
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"Flag"_s);
    enter(book, 0, u"A2", u"Y"_s);
    enter(book, 0, u"A3", u"N"_s);
    enter(book, 0, u"A4", u"Y"_s);
    enter(book, 0, u"B2", u"=$D2+E$1"_s);
    enter(book, 0, u"B3", u"hidden"_s);
    auto &sheet = book.sheets.first();
    sheet.filter.range = Range::parse(u"A1:B4");
    sheet.filter.values[0] = {u"Y"_s};
    auto source = sheet.cell({1, 1});
    CellStyle style;
    style.bold = true;
    source.style = book.registerStyle(style);
    sheet.setCell({1, 1}, source);
    editor->setWorkbook(book);
    QVERIFY(view->isRowHidden(2));

    view->selectRange(Range::parse(u"B2:B4"));
    editor->focusGrid();
    QTest::keyClick(view, Qt::Key_D, Qt::ControlModifier);
    const auto active = [editor]() -> const Sheet & { return editor->workbook().sheets.first(); };
    QCOMPARE(active().cell({3, 1}).formula, u"$D4+E$1"_s);
    QCOMPARE(active().cell({2, 1}).value, Value::string(u"hidden"_s));
    QVERIFY(editor->workbook().style(active().cell({3, 1}).style).bold);
    QCOMPARE(editor->history()->count(), 1);

    view->selectRange(Range::parse(u"C4"));
    editor->focusGrid();
    QTest::keyClick(view, Qt::Key_R, Qt::ControlModifier);
    QCOMPARE(active().cell({3, 2}).formula, u"$D4+F$1"_s);
    QCOMPARE(editor->history()->count(), 2);
    editor->history()->undo();
    editor->history()->undo();
    QVERIFY(!active().cell({3, 1}).hasContent() && !active().cell({3, 2}).hasContent());

    view->selectRange(Range::parse(u"B4"));
    editor->fillDown();
    QCOMPARE(active().cell({3, 1}).formula, u"$D4+E$1"_s);
    QCOMPARE(active().cell({2, 1}).value, Value::string(u"hidden"_s));
    editor->history()->undo();

    book.protectedDocument = true;
    editor->setWorkbook(book);
    view->selectRange(Range::parse(u"B2:C4"));
    editor->fillDown();
    editor->fillRight();
    QVERIFY(editor->history()->isClean());
    QCOMPARE(editor->workbook().sheets.first().cell({3, 1}).value, Value{});
}

void SpreadsheetTests::batchInputAndValidation()
{
    SpreadsheetEditor editor;
    editor.show();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    auto *view = editor.findChild<SheetView *>();
    auto *formula = editor.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(view && formula);
    auto book = Workbook::blank();
    enter(book, 0, u"A2", u"10"_s);
    enter(book, 0, u"A3", u"20"_s);
    enter(book, 0, u"A4", u"30"_s);
    enter(book, 0, u"B1", u"1"_s);
    enter(book, 0, u"C1", u"2"_s);
    enter(book, 0, u"C3", u"hidden"_s);
    enter(book, 0, u"D2", u"Y"_s);
    enter(book, 0, u"D3", u"N"_s);
    enter(book, 0, u"D4", u"Y"_s);
    auto &sheet = book.sheets.first();
    sheet.filter.range = Range::parse(u"D1:D4");
    sheet.filter.values[3] = {u"Y"_s};
    CellStyle asText;
    asText.numberFormat = u"@"_s;
    sheet.setCell({3, 2}, Cell{.style = book.registerStyle(asText)});
    const auto block = Range::parse(u"B2:C4");
    editor.setWorkbook(book);
    view->selectRange(block);
    // Start editing from the grid with a real keystroke, as when typing over a selection.
    QTest::keyClick(view, Qt::Key_Equal);
    auto *inlineEdit = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    QVERIFY(inlineEdit && inlineEdit->objectName() == u"cellEdit");
    inlineEdit->selectAll();
    QTest::keyClicks(inlineEdit, "=$A2+B$1");
    QTest::keyClick(inlineEdit, Qt::Key_Return, Qt::ControlModifier);
    const auto active = [&editor]() -> const Sheet & { return editor.workbook().sheets.first(); };
    QCOMPARE(view->selectedRange(), block);
    QCOMPARE(active().cell({1, 1}).formula, u"$A2+B$1"_s);
    QCOMPARE(active().cell({3, 1}).formula, u"$A4+B$1"_s);
    QCOMPARE(active().cell({3, 2}).value, Value::string(u"=$A2+B$1"_s));
    QCOMPARE(active().cell({2, 2}).value, Value::string(u"hidden"_s));
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"C2"), Value::numeric(12));
    QCOMPARE(editor.history()->count(), 1);
    editor.history()->undo();
    QVERIFY(!active().cell({1, 1}).hasContent() && !active().cell({3, 2}).hasContent());
    editor.history()->redo();
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"B4"), Value::numeric(31));
    editor.history()->undo();

    view->selectRanges({block, Range::parse(u"E4")}, {1, 1}, {3, 4});
    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "=$A2+1");
    QInputMethodEvent preedit(u"zhong"_s, {});
    QApplication::sendEvent(formula, &preedit);
    QTest::keyClick(formula, Qt::Key_Return, Qt::ControlModifier);
    QVERIFY(editor.history()->isClean() && formula->isModified());
    QInputMethodEvent clearPreedit;
    QApplication::sendEvent(formula, &clearPreedit);
    QTest::keyClick(formula, Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier);
    QCOMPARE(active().cell({3, 4}).formula, u"$A4+1"_s);
    QCOMPARE(view->selectedRanges().size(), 2);
    editor.history()->undo();
    QVERIFY(!active().cell({3, 4}).hasContent());

    sheet.validations = {{.range = Range::parse(u"B4"), .type = u"whole"_s, .operation = u"lessThan"_s, .first = u"10"_s}};
    enter(book, 0, u"B2", u"42"_s);
    editor.setWorkbook(book);
    view->selectRange(block);
    int validationAlerts = 0;
    QTimer dismiss;
    connect(&dismiss, &QTimer::timeout, &editor, [&] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            ++validationAlerts;
            message->reject();
        }
    });
    dismiss.start(5);
    editor.fillDown();
    QCOMPARE(validationAlerts, 1);
    QVERIFY(editor.history()->isClean());

    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "20");
    QTest::keyClick(formula, Qt::Key_Return, Qt::ControlModifier);
    dismiss.stop();
    QCOMPARE(validationAlerts, 2);
    QCOMPARE(formula->text(), u"20"_s);
    QVERIFY(formula->isModified());
    QVERIFY(editor.history()->isClean());
    QCOMPARE(editor.workbook().sheets.first().cell({1, 1}).value, Value::numeric(42));
    QVERIFY(!editor.workbook().sheets.first().cell({3, 1}).hasContent());

    // The dialog uses the same transaction and leaves the filtered-out cell untouched.
    formula->setText(u"42"_s);
    view->selectRange(Range::parse(u"C2:C4"));
    bool opened = false;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
        if (dialog) {
            opened = true;
            dialog->setTextValue(u"批量"_s);
            dialog->accept();
        }
    });
    editor.inputSelectionDialog();
    QVERIFY(opened);
    QCOMPARE(active().cell({1, 2}).value, Value::string(u"批量"_s));
    QCOMPARE(active().cell({2, 2}).value, Value::string(u"hidden"_s));
    QCOMPARE(active().cell({3, 2}).value, Value::string(u"批量"_s));
    QCOMPARE(editor.history()->count(), 1);
}

void SpreadsheetTests::copyVisibleCellsWithFormulas()
{
    SpreadsheetEditor editor;
    auto *view = editor.findChild<SheetView *>();
    QVERIFY(view);
    auto book = Workbook::blank();
    auto &sheet = book.sheets.first();
    sheet.filter.range = Range::parse(u"A1:D5");
    sheet.filter.values[0] = {u"Y"_s};
    sheet.hiddenRows.insert(3);
    sheet.hiddenColumns.insert(2);
    for (int row = 1; row <= 4; ++row) {
        const auto n = QString::number(row + 1);
        enter(book, 0, u'A' + n, row == 2 ? u"N"_s : u"Y"_s);
        enter(book, 0, u'B' + n, QString::number(10 * row));
        enter(book, 0, u'C' + n, u"private"_s);
        enter(book, 0, u'D' + n, u"=B"_s + n);
    }
    editor.setWorkbook(book);
    view->selectRange(Range::parse(u"A2:D5"));
    editor.copy();
    const auto visible = u"Y\t10\t10\nY\t40\t40"_s;
    QCOMPARE(QApplication::clipboard()->text(), visible);
    const auto active = [&editor]() -> const Sheet & { return editor.workbook().sheets.first(); };

    view->selectRange(Range::parse(u"F8"));
    editor.paste();
    QCOMPARE(active().cell({7, 7}).formula, u"F8"_s);
    QCOMPARE(active().cell({8, 7}).formula, u"F9"_s);
    QCOMPARE(active().cell({8, 6}).value, Value::numeric(40));
    QVERIFY(!active().cell({9, 7}).hasContent());
    editor.history()->undo();

    view->selectRange(Range::parse(u"F10"));
    editor.pasteSpecial(SpreadsheetEditor::PasteMode::Transpose);
    QCOMPARE(active().cell({11, 6}).formula, u"E12"_s);
    editor.history()->undo();

    view->selectRange(Range::parse(u"C2:C5"));
    editor.copyVisibleCells();
    QCOMPARE(QApplication::clipboard()->text(), visible);

    sheet.filter = {};
    editor.setWorkbook(book);
    view->selectRange(Range::parse(u"A2:D5"));
    editor.copy();
    QVERIFY(QApplication::clipboard()->text().contains(u"private"));
    editor.copyVisibleCells();
    QCOMPARE(QApplication::clipboard()->text(), u"Y\t10\t10\nN\t20\t20\nY\t40\t40"_s);
}

void SpreadsheetTests::roundTrip()
{
    auto book = Workbook::blank();
    book.sheets.append(Sheet(u"汇总"_s));
    book.sheets.append(Sheet(u"隐藏"_s));
    book.sheets[2].visibility = Sheet::Hidden;
    book.active = 1;
    book.date1904 = true;
    enter(book, 0, u"A1", u"12"_s);
    enter(book, 0, u"A2", u"20"_s);
    enter(book, 1, u"B2", u"=SUM(Sheet1!A1:A2)"_s);
    enter(book, 1, u"A3", u"1904/1/1 06:00"_s);
    enter(book, 1, u"B3", u"12.5%"_s);
    enter(book, 1, u"B6", u"TRUE"_s);
    const QString escaped = u" 中文 _x000D_ \r\nemoji 🙂 "_s;
    book.sheets[1].setCell({8, 0}, Cell{.value = Value::string(escaped)});
    QVERIFY(book.sheets[1].addMerge(Range::parse(u"A9:C10")));
    book.sheets[1].columnWidths.insert(0, 143);
    book.sheets[1].rowHeights.insert(8, 44);
    book.sheets[1].hiddenRows.insert(11);
    book.sheets[1].hiddenColumns.insert(5);
    book.sheets[1].gridLines = false;
    book.sheets[1].zoom = 125;
    auto style = book.style(0);
    style.bold = true;
    style.background = QColor(u"#ccffdd"_s);
    style.foreground = QColor(u"#005544"_s);
    style.horizontal = Qt::AlignRight;
    style.numberFormat = u"#,##0.00"_s;
    style.bottom = {u"thin"_s, QColor(u"#005544"_s)};
    const auto id = book.registerStyle(style);
    book.sheets[1].columnStyles.insert(5, id);
    book.sheets[1].rowStyles.insert(6, 0);
    book.sheets[1].setCell({0, 5}, {});
    auto total = book.sheets.at(1).cell({1, 1});
    total.style = id;
    book.sheets[1].setCell({1, 1}, total);

    QTemporaryDir dir;
    const auto path = dir.filePath(u"回归工作簿.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QCOMPARE(reopened.active, 1);
    QVERIFY(reopened.date1904);
    QVERIFY(reopened.compatibility.isEmpty());
    QCOMPARE(reopened.sheets.at(2).visibility, Sheet::Hidden);
    const auto &sheet = reopened.sheets.at(1);
    QCOMPARE(sheet.cell({8, 0}).value, Value::string(escaped));
    QCOMPARE(sheet.cell({5, 1}).value, Value::boolean(true));
    QCOMPARE(sheet.cell({2, 0}).value, Value::numeric(0.25));
    QCOMPARE(cellInputText(reopened, sheet.cell({2, 0})), u"1904-01-01 06:00:00"_s);
    QCOMPARE(sheet.cell({2, 1}).value, Value::numeric(0.125));
    QCOMPARE(cellInputText(reopened, sheet.cell({2, 1})), u"12.5%"_s);
    QCOMPARE(sheet.cell({0, 5}).style, 0);
    QCOMPARE(sheet.cell({6, 5}).style, 0);
    QCOMPARE(sheet.cell({7, 5}).style, id);
    QCOMPARE(sheet.cell({1, 1}).formula, u"SUM(Sheet1!A1:A2)"_s);
    QCOMPARE(sheet.cell({1, 1}).savedResult, Value::numeric(32));
    QCOMPARE(result(reopened, calculate(reopened), 1, u"B2"), Value::numeric(32));
    QCOMPARE(displayValue(sheet.cell({1, 1}).savedResult, reopened.style(id), true), u"32.00"_s);
    QCOMPARE(reopened.style(id).background, style.background);
    QCOMPARE(reopened.style(id).bottom, style.bottom);
    QCOMPARE(sheet.merges(), book.sheets.at(1).merges());
    QCOMPARE(sheet.columnWidths.value(0), 143);
    QCOMPARE(sheet.rowHeights.value(8), 44);
    QVERIFY(sheet.hiddenRows.contains(11));
    QVERIFY(sheet.hiddenColumns.contains(5));
    QCOMPARE(sheet.zoom, 125);
    QVERIFY(!sheet.gridLines);
}

void SpreadsheetTests::sharedFormulaAndCompatibility()
{
    QTemporaryDir dir;
    auto book = Workbook::blank();
    const auto path = dir.filePath(u"shared.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    parts[u"xl/worksheets/sheet1.xml"_s] = R"XML(
<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <sheetViews><sheetView workbookViewId="0"><pane ySplit="1" state="split"/></sheetView></sheetViews>
  <sheetData>
<row r="1"><c r="A1"><v>5</v></c><c r="B1"><f t="shared" si="0" ref="B1:B2">A1*2</f><v>10</v></c></row>
<row r="2"><c r="A2"><v>11</v></c><c r="B2"><f t="shared" si="0"/><v>22</v></c></row>
  </sheetData>
  <autoFilter ref="A1:B2"><filterColumn colId="0"><customFilters><customFilter operator="greaterThan" val="3"/></customFilters></filterColumn></autoFilter>
</worksheet>)XML";
    QVERIFY2(writeZip(path, parts, error), qPrintable(error));
    QVERIFY2(readXlsx(path, book, error), qPrintable(error));
    QCOMPARE(book.sheets.at(0).cell({1, 1}).formula, u"A2*2"_s);
    QCOMPARE(result(book, calculate(book), 0, u"B2"), Value::numeric(22));
    QVERIFY(book.compatibility.contains(u"拆分窗格"_s));
    QCOMPARE(book.sheets.at(0).filter.conditions.value(0).criteria.first().operand, u"3"_s);
    parts[u"xl/worksheets/sheet1.xml"_s].replace("</sheetData>", "</sheetData><sheetProtection sheet=\"1\"/>");
    QVERIFY2(writeZip(path, parts, error), qPrintable(error));
    QVERIFY2(readXlsx(path, book, error), qPrintable(error));
    QVERIFY(book.protectedDocument);
    QVERIFY(!writeXlsx(path, book, calculate(book), error));
}

void SpreadsheetTests::nativeEditAndHistory()
{
    MainWindow window;
    window.show();
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(editor && view && formula);
    view->setFocus();
    QApplication::processEvents();
    QTest::keyClick(view, Qt::Key_1);
    auto *inlineEditor = view->findChild<QLineEdit *>(u"cellEdit"_s);
    QVERIFY(inlineEditor);
    QTest::keyClick(inlineEditor, Qt::Key_2);
    QCOMPARE(inlineEditor->text(), u"12"_s);
    QTest::keyClick(inlineEditor, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(editor->workbook().sheets.at(0).cell({0, 0}).value, Value::numeric(12));

    editor->goTo(u"B1"_s);
    formula->setFocus();
    QTest::keyClicks(formula, "=A1*2");
    QTest::keyClick(formula, Qt::Key_Return);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B1"), Value::numeric(24));

    editor->goTo(u"C1"_s);
    formula->setFocus();
    QTest::keyClicks(formula, "12.5%");
    QTest::keyClick(formula, Qt::Key_Return);
    QCOMPARE(editor->workbook().sheets.at(0).cell({0, 2}).value, Value::numeric(0.125));
    QCOMPARE(view->currentAddress(), Address::parse(u"C2"));
    editor->goTo(u"C1"_s);
    QCOMPARE(formula->text(), u"12.5%"_s);
    editor->history()->undo();
    QCOMPARE(editor->workbook().sheets.at(0).cell({0, 2}).value, Value{});
    editor->history()->redo();
    QCOMPARE(formula->text(), u"12.5%"_s);

    editor->goTo(u"A2"_s);
    editor->focusGrid();
    QInputMethodEvent ime;
    ime.setCommitString(u"原生表格"_s);
    QCoreApplication::sendEvent(view, &ime);
    inlineEditor = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    QVERIFY(inlineEditor);
    QTest::keyClick(inlineEditor, Qt::Key_Return);
    QApplication::processEvents();
    QCOMPARE(editor->workbook().sheets.at(0).cell({1, 0}).value, Value::string(u"原生表格"_s));

    editor->goTo(u"A1:B2"_s);
    editor->copy();
    editor->goTo(u"A3"_s);
    editor->paste();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B3"), Value::numeric(24));
    editor->history()->undo();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B3"), Value{});
    editor->history()->redo();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B3"), Value::numeric(24));

    editor->goTo(u"A1"_s);
    editor->changeAxis(true, true);
    QCOMPARE(editor->workbook().sheets.at(0).cell({1, 1}).formula, u"A2*2"_s);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B2"), Value::numeric(24));
    editor->history()->undo();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B1"), Value::numeric(24));
    editor->addSheet();
    QCOMPARE(editor->workbook().active, 1);
    editor->history()->undo();
    QCOMPARE(editor->workbook().sheets.size(), 1);
    editor->history()->redo();
    QCOMPARE(editor->workbook().sheets.size(), 2);
}

void SpreadsheetTests::inlineEditorPaint()
{
    auto book = Workbook::blank();
    auto &sheet = book.sheets[0];
    sheet.defaultColumnWidth = 70;
    sheet.defaultRowHeight = 24;
    const QColor fill(u"#dceafb"_s);
    const QColor ink(u"#213c71"_s);
    const int style = book.registerStyle({.foreground = ink, .background = fill, .horizontal = Qt::AlignRight});
    enter(book, 0, u"D3", u"42"_s);
    auto cell = sheet.cell({2, 3});
    cell.style = style;
    sheet.setCell({2, 3}, cell);
    QVERIFY(sheet.addMerge(Range::parse(u"B5:C6")));

    MainWindow window;
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    QVERIFY(editor && view);
    editor->setWorkbook(book);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto edit = [&](const QString &address) -> QLineEdit * {
        editor->goTo(address);
        QTest::keyClick(view, Qt::Key_F2);
        QApplication::processEvents();
        return qobject_cast<QLineEdit *>(QApplication::focusWidget());
    };
    const auto cellRect = [&] { return view->visualRect(view->currentIndex()); };
    const auto bounds = [&] { return cellRect().adjusted(-1, -1, 0, 0); };
    const auto caret = [](QLineEdit *line) {
        return line->inputMethodQuery(Qt::ImCursorRectangle).toRect().translated(line->pos());
    };
    const auto paint = [&] { return view->viewport()->grab(); };
    const auto frameColor = QColor(u"#147653"_s);
    const auto checkFrame = [&](const QRect &rect, const QColor &background) {
        const auto frame = paint();
        const auto image = frame.toImage();
        const auto scale = frame.devicePixelRatio();
        const auto pixel = [&](QPoint point) { return image.pixelColor(point * scale); };
        QCOMPARE(pixel({rect.left(), rect.center().y()}), frameColor);
        QCOMPARE(pixel({rect.right(), rect.center().y()}), frameColor);
        QCOMPARE(pixel({rect.center().x(), rect.top()}), frameColor);
        QCOMPARE(pixel({rect.center().x(), rect.bottom()}), frameColor);
        QCOMPARE(pixel({rect.left() + 2, rect.center().y()}), background);
        QCOMPARE(pixel({rect.center().x(), rect.top() + 2}), background);
    };

    auto *line = edit(u"B2"_s);
    QVERIFY(line && line->objectName() == u"cellEdit");
    const auto initialBounds = bounds();
    QCOMPARE(line->geometry(), initialBounds);
    QCOMPARE(line->cursor().shape(), Qt::IBeamCursor);
    QVERIFY(qAbs(caret(line).center().x() - (cellRect().left() + 6)) <= 1);
    checkFrame(initialBounds, Qt::white);

    line->insert(QString(24, u'W'));
    const auto extended = line->geometry();
    QCOMPARE(extended.topLeft(), initialBounds.topLeft());
    QCOMPARE(extended.bottom(), initialBounds.bottom());
    QVERIFY(extended.right() > initialBounds.right());
    checkFrame(extended, Qt::white);
    const auto expanded = paint();
    const auto expandedImage = expanded.toImage();
    for (int y = initialBounds.top() + 2; y < initialBounds.bottom() - 1; ++y)
        QVERIFY(expandedImage.pixelColor(QPoint(initialBounds.right(), y) * expanded.devicePixelRatio()) != frameColor);
    QTest::keyClick(line, Qt::Key_Escape);
    QCOMPARE(editor->workbook().sheets.first().cell({1, 1}).value, Value{});

    line = edit(u"D3"_s);
    QVERIFY(line && line->objectName() == u"cellEdit");
    QCOMPARE(line->geometry(), bounds());
    QVERIFY(line->alignment().testFlag(Qt::AlignRight));
    QCOMPARE(line->palette().color(QPalette::Text), ink);
    QVERIFY(qAbs(caret(line).center().x() - (cellRect().right() - 6)) <= 2);
    checkFrame(bounds(), fill);
    QTest::keyClick(line, Qt::Key_Escape);

    line = edit(u"B5"_s);
    QVERIFY(line && line->objectName() == u"cellEdit");
    QCOMPARE(line->geometry(), bounds());
    checkFrame(bounds(), Qt::white);
    QTest::keyClick(line, Qt::Key_Escape);
}

void SpreadsheetTests::selectionOutlineRepaint()
{
    auto book = Workbook::blank();
    book.sheets[0].defaultColumnWidth = 30;
    book.sheets[0].defaultRowHeight = 12;
    const auto results = calculate(book);
    SheetModel model(book, results, nullptr);
    SheetView view(nullptr);
    view.setModel(&model);
    view.applyGeometry(book.sheets.first());
    view.resize(390, 390);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *viewport = view.viewport();
    const auto cell = [&](int row, int column) { return view.visualRect(model.index(row, column)); };
    const auto dragTo = [&](const QPoint &point) {
        QMouseEvent move(QEvent::MouseMove, point, viewport->mapToGlobal(point),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &move);
        QApplication::processEvents();
    };
    const auto pixel = [&](const QPoint &point) {
        // Read the backing store. QWidget::grab would repaint the viewport and hide stale edges.
        const auto frame = view.windowHandle()->screen()->grabWindow(view.winId());
        const auto position = viewport->mapTo(&view, point) * frame.devicePixelRatio();
        return frame.rect().contains(position) ? frame.toImage().pixelColor(position) : QColor{};
    };

    const QColor outline(u"#147653"_s);
    const auto start = cell(1, 1).center();
    const auto oldBottom = QPoint(cell(11, 3).center().x(), view.rowViewportPosition(12) - 2);
    const auto newBottom = QPoint(cell(6, 2).center().x(), view.rowViewportPosition(7) - 2);
    const auto innerRight = QPoint(view.columnViewportPosition(4) - 2, cell(3, 3).center().y());
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, start);
    dragTo(cell(6, 3).center());
    QCOMPARE(view.selectedRange(), Range::parse(u"B2:D7"));
    QCOMPARE(pixel(newBottom), outline);
    QCOMPARE(pixel(innerRight), outline);

    dragTo(cell(11, 5).center());
    QCOMPARE(view.selectedRange(), Range::parse(u"B2:F12"));
    QCOMPARE(pixel(oldBottom), outline);
    QVERIFY(pixel(newBottom) != outline);
    QVERIFY(pixel(innerRight) != outline);

    dragTo(cell(6, 3).center());
    QCOMPARE(view.selectedRange(), Range::parse(u"B2:D7"));
    QCOMPARE(pixel(newBottom), outline);
    QVERIFY(pixel(oldBottom) != outline);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, cell(6, 3).center());

    view.verticalScrollBar()->setValue(11);
    QApplication::processEvents();
    const auto scrolledBottom = QPoint(cell(6, 2).center().x(), view.rowViewportPosition(7) - 2);
    QCOMPARE(pixel(scrolledBottom), outline);
    QVERIFY(pixel(newBottom) != outline);

    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, cell(0, 7).center());
    QApplication::processEvents();
    QCOMPARE(view.selectedRange(), Range::parse(u"H1"));
    QVERIFY(pixel(scrolledBottom) != outline);

    view.setClipboardOutline(Range::parse(u"B2:D7"));
    QApplication::processEvents();
    const auto copyEdge = [&](int x) {
        const QPoint point(cell(6, 2).left() + x, scrolledBottom.y());
        return pixel(point) == outline || pixel(point + QPoint(0, 1)) == outline;
    };
    int edgePixels = 0;
    for (int x = 0; x < 18; ++x)
        edgePixels += copyEdge(x);
    QVERIFY(edgePixels > 0 && edgePixels < 18);
    QTest::keyClick(&view, Qt::Key_Escape);
    QApplication::processEvents();
    for (int x = 0; x < 18; ++x)
        QVERIFY(!copyEdge(x));
}

void SpreadsheetTests::singleCellSelectionPaint()
{
    auto book = Workbook::blank();
    auto &sheet = book.sheets[0];
    sheet.defaultColumnWidth = 32;
    sheet.defaultRowHeight = 16;
    const QColor borderColor(u"#344c43"_s);
    const Border border{u"thin"_s, borderColor};
    const auto style = book.registerStyle({.top = border, .right = border, .bottom = border, .left = border});
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 5; ++column)
            sheet.setCell({row, column}, Cell{.style = style});
    }

    const auto results = calculate(book);
    SheetModel model(book, results, nullptr);
    SheetView view(nullptr);
    view.setModel(&model);
    view.applyGeometry(sheet);
    view.resize(385, 275);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *viewport = view.viewport();
    const auto select = [&](int row, int column) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, view.visualRect(model.index(row, column)).center());
        QApplication::processEvents();
    };
    const auto snapshot = [&] { return view.windowHandle()->screen()->grabWindow(view.winId()); };
    const auto origin = viewport->mapTo(&view, QPoint());
    const auto rect = view.visualRect(model.index(4, 2));
    const QRect corner(rect.bottomRight() - QPoint(6, 6), QSize(13, 13));

    select(1, 1);
    const auto baseline = snapshot();
    const auto scale = baseline.devicePixelRatio();
    const QRect backingCorner((origin + corner.topLeft()) * scale, corner.size() * scale);
    QVERIFY(baseline.rect().contains(backingCorner));
    const auto originalCorner = baseline.toImage().copy(backingCorner);
    select(4, 2);
    QCOMPARE(view.selectedRange(), Range::parse(u"C5"));
    const auto selected = snapshot().toImage();
    QVERIFY(selected.copy(backingCorner) != originalCorner);
    const QRect rightOfCell(rect.topRight() + QPoint(1, rect.height() - 7), QSize(6, 13));
    const QRect handleOverhang((origin + rightOfCell.topLeft()) * scale, rightOfCell.size() * scale);
    QVERIFY(selected.copy(handleOverhang) != baseline.toImage().copy(handleOverhang));
    view.setGridToolActive(true);
    QApplication::processEvents();
    QCOMPARE(snapshot().toImage().copy(handleOverhang), baseline.toImage().copy(handleOverhang));
    view.setGridToolActive(false);
    QApplication::processEvents();
    select(1, 1);
    QCOMPARE(snapshot().toImage().copy(backingCorner), originalCorner);

    const QColor outline(u"#147653"_s);
    const auto pixel = [&](QPoint point) { return selected.pixelColor((origin + point) * scale); };
    QCOMPARE(pixel({rect.left() - 1, rect.center().y()}), outline);
    QCOMPARE(pixel({rect.center().x(), rect.top() - 1}), outline);
    QCOMPARE(pixel({rect.right(), rect.center().y()}), outline);
    QCOMPARE(pixel({rect.center().x(), rect.bottom()}), outline);
    QCOMPARE(pixel({rect.left() - 1, rect.top() - 4}), borderColor);
    QCOMPARE(pixel({rect.left() - 2, rect.center().y()}), QColor(Qt::white));
    QCOMPARE(pixel(rect.center()), QColor(Qt::white));
}

void SpreadsheetTests::selectionGestures()
{
    auto book = Workbook::blank();
    auto &sheet = book.sheets[0];
    sheet.defaultColumnWidth = 48;
    sheet.defaultRowHeight = 22;
    sheet.hiddenRows.insert(4);
    sheet.hiddenColumns.insert(2);
    QVERIFY(sheet.addMerge(Range::parse(u"A2:B3")));
    for (const auto location : {u"D1", u"E1", u"H1", u"E20"})
        enter(book, 0, location, u"1"_s);
    const auto results = calculate(book);
    SheetModel model(book, results, nullptr);
    SheetView view(nullptr);
    view.resize(480, 370);
    view.setModel(&model);
    view.applyGeometry(sheet);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    auto *port = view.viewport();
    const auto center = [&](QStringView address) {
        const auto at = Address::parse(address);
        return view.visualRect(model.index(at.row, at.column)).center();
    };
    const auto drag = [&](QWidget *target, QPoint point) {
        QMouseEvent move(QEvent::MouseMove, point, target->mapToGlobal(point),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &move);
    };
    QTest::mousePress(port, Qt::LeftButton, Qt::NoModifier, center(u"D6"));
    drag(port, center(u"B1"));
    QTest::mouseRelease(port, Qt::LeftButton, Qt::NoModifier, center(u"B1"));
    QCOMPARE(view.selectedRange(), Range::parse(u"A1:D6"));
    QCOMPARE(view.currentAddress(), Address::parse(u"D6"));
    QCOMPARE(view.selectionFocus(), Address::parse(u"B1"));
    QTest::keyClick(&view, Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(view.selectedRange(), Range::parse(u"A2:D6"));
    QTest::keyClick(&view, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(view.selectedRange(), Range::parse(u"D2:D6"));

    QTest::mouseClick(port, Qt::LeftButton, Qt::NoModifier, center(u"D1"));
    QTest::mouseClick(port, Qt::LeftButton, Qt::MetaModifier, center(u"H1"));
    QCOMPARE(view.selectedRanges().size(), 2);
    QTest::mouseClick(port, Qt::LeftButton, Qt::MetaModifier, center(u"H1"));
    QCOMPARE(view.selectedRange(), Range::parse(u"D1"));
    QCOMPARE(view.currentAddress(), Address::parse(u"D1"));
    QTest::keyClick(&view, Qt::Key_Right, Qt::ControlModifier);
    QCOMPARE(view.currentAddress(), Address::parse(u"E1"));
    QTest::keyClick(&view, Qt::Key_Right, Qt::ControlModifier);
    QCOMPARE(view.currentAddress(), Address::parse(u"H1"));
    QTest::keyClick(&view, Qt::Key_End, Qt::ControlModifier);
    QCOMPARE(view.currentAddress(), Address::parse(u"H20"));
    QTest::keyClick(&view, Qt::Key_Home, Qt::ControlModifier);
    QCOMPARE(view.currentAddress(), Address::parse(u"A1"));

    auto *header = view.verticalHeader()->viewport();
    const auto row = [&](int at) { return QPoint(20, view.rowViewportPosition(at) + view.rowHeight(at) / 2); };
    QTest::mousePress(header, Qt::LeftButton, Qt::NoModifier, row(1));
    drag(header, row(3));
    QTest::mouseRelease(header, Qt::LeftButton, Qt::NoModifier, row(3));
    QCOMPARE(view.selectedRange(), (Range{{1, 0}, {3, MaxColumns - 1}}));
    QTest::keyClick(&view, Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(view.selectedRange(), (Range{{1, 0}, {5, MaxColumns - 1}}));
    view.selectRange(Range::parse(u"D6:E8"));
    QTest::keyClick(&view, Qt::Key_Space, Qt::ControlModifier);
    QCOMPARE(view.selectedRange(), (Range{{0, 3}, {MaxRows - 1, 4}}));
    QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(view.selectedRange().size(), qint64(MaxRows) * MaxColumns);

    view.selectRange(Range::parse(u"H1"));
    const auto start = center(u"H1");
    const QPoint outside(start.x(), port->height() + 35);
    QTest::mousePress(port, Qt::LeftButton, Qt::NoModifier, start);
    drag(port, outside);
    QTRY_VERIFY(view.verticalScrollBar()->value() > 0);
    QTest::mouseRelease(port, Qt::LeftButton, Qt::NoModifier, outside);
    QVERIFY(view.selectedRange().last.row > 10);
    view.verticalScrollBar()->setValue(0);
    sheet.freeze = {1, 1};
    view.applyGeometry(sheet);
    auto *corner = view.findChildren<SheetView *>().last();
    QVERIFY(corner->isVisible());
    const auto pinned = corner->visualRect(model.index(0, 0)).center();
    QTest::mousePress(corner->viewport(), Qt::LeftButton, Qt::NoModifier, pinned);
    const auto crossing = corner->viewport()->mapFromGlobal(port->mapToGlobal(center(u"D6")));
    drag(corner->viewport(), crossing);
    QTest::mouseRelease(corner->viewport(), Qt::LeftButton, Qt::NoModifier, crossing);
    QCOMPARE(view.currentAddress(), Address::parse(u"A1"));
    QCOMPARE(view.selectedRange(), Range::parse(u"A1:D6"));
}

void SpreadsheetTests::selectionPointerAlignment()
{
    auto book = Workbook::blank();
    auto &sheet = book.sheets[0];
    sheet.zoom = 125;
    sheet.rowHeights.insert(6, 41);
    sheet.hiddenRows.insert(2);
    const auto results = calculate(book);
    SheetModel model(book, results, nullptr);
    SheetView view(nullptr);
    view.resize(570, 420);
    view.setModel(&model);
    view.applyGeometry(sheet);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.verticalScrollBar()->setValue(19);

    const auto mouse = [](QWidget *target, QEvent::Type type, QPointF point) {
        const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        const auto held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, point, target->mapToGlobal(point), button, held, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    };
    const auto click = [&](QWidget *target, QPointF point) {
        mouse(target, QEvent::MouseButtonPress, point);
        mouse(target, QEvent::MouseButtonRelease, point);
    };
    auto *port = view.viewport();
    const int x = view.columnViewportPosition(2) + view.columnWidth(2) / 2;
    const int boundary = view.rowViewportPosition(7);
    QVERIFY(port->rect().contains(x, boundary));
    click(port, {qreal(x), boundary - 0.25});
    QCOMPARE(view.selectedRange(), Range::parse(u"C7"));
    click(port, {qreal(x), boundary + 0.25});
    QCOMPARE(view.selectedRange(), Range::parse(u"C8"));

    const QPointF start(x, view.rowViewportPosition(4) + view.rowHeight(4) / 2);
    mouse(port, QEvent::MouseButtonPress, start);
    mouse(port, QEvent::MouseMove, {qreal(x), boundary - 0.25});
    mouse(port, QEvent::MouseButtonRelease, {qreal(x), boundary - 0.25});
    QCOMPARE(view.selectedRange(), Range::parse(u"C5:C7"));

    const auto cursor = port->cursor();
    QCOMPARE(cursor.shape(), Qt::BitmapCursor);
    const auto artwork = cursor.pixmap().deviceIndependentSize();
    QCOMPARE(cursor.hotSpot(), QPoint(int(artwork.width() / 2), int(artwork.height() / 2)));

    sheet.freeze = {2, 1};
    view.applyGeometry(sheet);
    view.verticalScrollBar()->setValue(90);
    const auto panes = view.findChildren<SheetView *>(QString{}, Qt::FindDirectChildrenOnly);
    QCOMPARE(panes.size(), 3);
    auto *top = panes.first();
    QVERIFY(top->isVisible());
    const auto pinnedX = top->columnViewportPosition(2) + top->columnWidth(2) / 2;
    const auto pinnedEdge = top->rowViewportPosition(1) + top->rowHeight(1);
    QCOMPARE(top->viewport()->height(), pinnedEdge);
    click(top->viewport(), {qreal(pinnedX), pinnedEdge - 0.25});
    QCOMPARE(view.selectedRange(), Range::parse(u"C2"));
}

void SpreadsheetTests::fillHandleAndFormulaCaret()
{
    auto book = Workbook::blank();
    enter(book, 0, u"B2", u"2"_s);
    enter(book, 0, u"B3", u"5"_s);
    enter(book, 0, u"C2", u"=B2*$B$2"_s);
    enter(book, 0, u"C3", u"=B3*$B$2"_s);
    SpreadsheetEditor editor;
    editor.resize(960, 620);
    editor.setWorkbook(book);
    editor.show();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    editor.activateWindow();
    auto *view = editor.findChild<SheetView *>();
    auto *formula = editor.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(view && formula);
    auto *port = view->viewport();
    const auto rect = [&](QStringView address) {
        const auto at = Address::parse(address);
        return view->visualRect(view->model()->index(at.row, at.column));
    };
    const auto move = [&](QPoint point, Qt::MouseButtons buttons) {
        QMouseEvent event(QEvent::MouseMove, point, port->mapToGlobal(point), Qt::NoButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(port, &event);
    };

    editor.goTo(u"B2:C3"_s);
    const auto handle = rect(u"C3").bottomRight();
    move(rect(u"B2").center(), Qt::NoButton);
    QCOMPARE(port->cursor().shape(), Qt::BitmapCursor);
    move(handle, Qt::NoButton);
    QCOMPARE(port->cursor().shape(), Qt::CrossCursor);
    const auto bottom = rect(u"C6").center();
    QTest::mousePress(port, Qt::LeftButton, Qt::NoModifier, handle);
    move(bottom, Qt::LeftButton);
    QCOMPARE(view->selectedRange(), Range::parse(u"B2:C3"));
    QTest::mouseRelease(port, Qt::LeftButton, Qt::NoModifier, bottom);
    QCOMPARE(view->selectedRange(), Range::parse(u"B2:C6"));
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"B6")).value, Value::numeric(14));
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"C6")).formula, u"B6*$B$2"_s);
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"C6"), Value::numeric(28));
    editor.history()->undo();
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"C6"), Value{});
    editor.history()->redo();
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"C6"), Value::numeric(28));

    editor.goTo(u"E2"_s);
    formula->setFocus();
    QTest::keyClicks(formula, "=SUM(");
    QTest::mousePress(port, Qt::LeftButton, Qt::NoModifier, rect(u"B2").center());
    move(rect(u"B6").center(), Qt::LeftButton);
    QTest::mouseRelease(port, Qt::LeftButton, Qt::NoModifier, rect(u"B6").center());
    QCOMPARE(view->currentAddress(), Address::parse(u"E2"));
    QCOMPARE(formula->text(), u"=SUM(B2:B6"_s);
    QTest::keyClick(formula, Qt::Key_F4);
    QCOMPARE(formula->text(), u"=SUM($B$2:$B$6"_s);
    QTest::keyClick(formula, Qt::Key_F4);
    QCOMPARE(formula->text(), u"=SUM(B$2:B$6"_s);
    QTest::keyClicks(formula, ")");
    QTest::keyClick(formula, Qt::Key_Return);
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"E2"), Value::numeric(40));

    editor.goTo(u"E2"_s);
    QTest::keyClick(view, Qt::Key_F2);
    auto *inlineEditor = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    QVERIFY(inlineEditor && inlineEditor->objectName() == u"cellEdit");
    QCOMPARE(inlineEditor->cursorPosition(), inlineEditor->text().size());
    QVERIFY(!inlineEditor->hasSelectedText());
    QTest::keyClicks(inlineEditor, "+");
    QTest::mouseClick(port, Qt::LeftButton, Qt::NoModifier, rect(u"B2").center());
    QCOMPARE(inlineEditor->text(), u"=SUM(B$2:B$6)+B2"_s);
    QTest::keyClick(inlineEditor, Qt::Key_Tab);
    QCOMPARE(view->currentAddress(), Address::parse(u"F2"));
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"E2"), Value::numeric(42));
    QTest::keyClick(view, Qt::Key_Backtab, Qt::ShiftModifier);
    QCOMPARE(view->currentAddress(), Address::parse(u"E2"));

    editor.goTo(u"B2"_s);
    editor.toggleFreeze();
    editor.goTo(u"A1"_s);
    auto *pinned = qobject_cast<SheetView *>(QApplication::focusWidget());
    QVERIFY(pinned && pinned != view);
    QTest::keyClick(pinned, Qt::Key_F2);
    inlineEditor = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    QVERIFY(inlineEditor && pinned->isAncestorOf(inlineEditor));
    QTest::keyClick(inlineEditor, Qt::Key_Escape);
    QTest::keyClick(pinned, Qt::Key_Right);
    auto *topPane = qobject_cast<SheetView *>(QApplication::focusWidget());
    QVERIFY(topPane && topPane != pinned && topPane != view);
    QTest::keyClick(topPane, Qt::Key_Down);
    QCOMPARE(QApplication::focusWidget(), view);
    QCOMPARE(view->currentAddress(), Address::parse(u"B2"));
}

void SpreadsheetTests::formulaEditingAssistance()
{
    const auto nested = u"=IF(A1>0,SUM('地区,明细'!A1,RO"_s;
    const auto context = formulaCaret(nested, nested.size());
    QVERIFY(context.function && context.completion);
    QCOMPARE(context.function->name, u"SUM");
    QCOMPARE(context.argument, 1);
    QCOMPARE(nested.mid(context.completion->start), u"RO"_s);
    const auto quoted = uR"(=IF(TRUE,"A,""SUM)"_s;
    const auto quotedContext = formulaCaret(quoted, quoted.size());
    QVERIFY(quotedContext.function);
    QCOMPARE(quotedContext.argument, 1);
    QVERIFY(!quotedContext.completion.has_value());
    QVERIFY(!canPointAtFormulaOperand(quoted, quoted.size(), quoted.size()));

    SpreadsheetEditor editor;
    editor.resize(940, 630);
    editor.show();
    editor.activateWindow();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    auto *view = editor.findChild<SheetView *>();
    auto *formula = editor.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(view && formula);
    editor.goTo(u"D5"_s);
    formula->setFocus();
    QTest::keyClicks(formula, "=SU");
    auto *suggestions = view->findChild<QListWidget *>(u"formulaSuggestions"_s);
    auto *hint = view->findChild<QLabel *>(u"formulaArgumentHint"_s);
    QVERIFY(suggestions && suggestions->isVisible() && hint);
    QCOMPARE(suggestions->currentItem()->data(Qt::UserRole).toString(), u"SUM"_s);
    QInputMethodEvent composing(u"中"_s, {});
    QApplication::sendEvent(formula, &composing);
    QVERIFY(!suggestions->isVisible());
    QInputMethodEvent finishedComposition;
    QApplication::sendEvent(formula, &finishedComposition);
    QTRY_VERIFY(suggestions->isVisible());
    QTest::keyClick(formula, Qt::Key_Escape);
    QCOMPARE(formula->text(), u"=SU"_s);
    QVERIFY(formula->hasFocus() && !suggestions->isVisible());
    QTest::keyClicks(formula, "M");
    QVERIFY(suggestions->isVisible());
    QTest::keyClick(formula, Qt::Key_Tab);
    QCOMPARE(formula->text(), u"=SUM()"_s);
    QCOMPARE(formula->cursorPosition(), 5);
    QVERIFY(hint->isVisible() && hint->text().contains(u"<b>数值1</b>"));
    QTest::keyClick(formula, Qt::Key_Down);
    QCOMPARE(formula->text(), u"=SUM(D6)"_s);
    QTest::keyClick(formula, Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(formula->text(), u"=SUM(D6:D7)"_s);
    QCOMPARE(view->currentAddress(), Address::parse(u"D5"));
    QTest::keyClick(formula, Qt::Key_F4);
    QCOMPARE(formula->text(), u"=SUM($D$6:$D$7)"_s);
    QTest::keyClick(formula, Qt::Key_F2);
    const auto point = formula->cursorPosition();
    QTest::keyClick(formula, Qt::Key_Left);
    QCOMPARE(formula->cursorPosition(), point - 1);
    QCOMPARE(formula->text(), u"=SUM($D$6:$D$7)"_s);

    formula->setText(u"=IF(A8>0,SUM(B8,C9),0)"_s);
    formula->setModified(true);
    formula->setCursorPosition(int(formula->text().indexOf(u"C9"_s)));
    QVERIFY(hint->text().startsWith(u"SUM("));
    QVERIFY(hint->text().contains(u"<b>[数值2]</b>"));
    const auto colorAtTop = [view](QStringView address) {
        const auto at = Address::parse(address);
        const auto cell = view->visualRect(view->model()->index(at.row, at.column));
        const auto shot = view->viewport()->grab();
        const QPoint point(cell.center().x(), cell.top() - 1);
        return shot.toImage().pixelColor(point * shot.devicePixelRatio());
    };
    QCOMPARE(colorAtTop(u"A8"), QColor(u"#2864b3"_s));
    QCOMPARE(colorAtTop(u"B8"), QColor(u"#ad3456"_s));
    QCOMPARE(colorAtTop(u"C9"), QColor(u"#644caf"_s));
    QTest::keyClick(formula, Qt::Key_Escape);
    QVERIFY(!hint->isVisible() && !suggestions->isVisible());
    QVERIFY(colorAtTop(u"B8") != QColor(u"#ad3456"_s));
    QVERIFY(editor.workbook().sheets.first().cell(Address::parse(u"D5")).formula.isEmpty());

    editor.goTo(u"F4"_s);
    formula->setFocus();
    QTest::keyClicks(formula, "=RO");
    QVERIFY(suggestions->isVisible() && suggestions->currentItem());
    QTest::mouseClick(suggestions->viewport(), Qt::LeftButton, Qt::NoModifier,
        suggestions->visualItemRect(suggestions->currentItem()).center());
    QVERIFY(formula->hasFocus());
    QCOMPARE(formula->text(), u"=ROUND()"_s);
    QCOMPARE(view->currentAddress(), Address::parse(u"F4"));
    QTest::keyClick(formula, Qt::Key_Escape);

    editor.goTo(u"E2"_s);
    editor.focusGrid();
    QTest::keyClicks(view, "=");
    auto *line = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    QVERIFY(line && line->objectName() == u"cellEdit");
    QTest::keyClicks(line, "SU");
    QVERIFY(suggestions->isVisible());
    QTest::keyClick(line, Qt::Key_Tab);
    QCOMPARE(line->text(), u"=SUM()"_s);
    QCOMPARE(view->currentAddress(), Address::parse(u"E2"));
    QTest::keyClicks(line, "42)");
    QCOMPARE(line->text(), u"=SUM(42)"_s);
    QTest::keyClick(line, Qt::Key_Return);
    QCOMPARE(result(editor.workbook(), editor.results(), 0, u"E2"), Value::numeric(42));
    QCOMPARE(view->currentAddress(), Address::parse(u"E3"));
}

void SpreadsheetTests::sharedCellBorders()
{
    auto book = Workbook::blank();
    auto &sheet = book.sheets[0];
    sheet.defaultColumnWidth = 44;
    sheet.defaultRowHeight = 24;
    const QColor red(u"#90251e"_s);
    const QColor blue(u"#294c90"_s);
    const QColor grid(u"#dce6e1"_s);
    const Border primary{u"thin"_s, red};
    const Border other{u"thin"_s, blue};
    const auto setStyle = [&](QStringView address, const CellStyle &style) {
        sheet.setCell(Address::parse(address), Cell{.style = book.registerStyle(style)});
    };
    setStyle(u"A1", {.top = primary, .right = primary, .bottom = primary, .left = primary});
    setStyle(u"B1", {.left = other});
    setStyle(u"A2", {.top = other});
    setStyle(u"C1", {.right = primary});
    setStyle(u"E1", {.left = other});
    sheet.hiddenColumns.insert(3);
    setStyle(u"F3", {.left = {u"double"_s, blue}});

    QVERIFY(sheet.addMerge(Range::parse(u"A4:B6")));
    setStyle(u"A4", {.top = primary, .right = primary, .bottom = primary, .left = primary});
    setStyle(u"B5", {.right = other});
    setStyle(u"B6", {.bottom = other});
    for (int row = 3; row <= 5; ++row)
        sheet.setCell({row, 2}, Cell{.style = book.registerStyle({.left = primary})});

    const auto results = calculate(book);
    SheetModel model(book, results, nullptr);
    SheetView view(nullptr);
    view.setModel(&model);
    view.applyGeometry(sheet);
    view.resize(440, 310);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.selectRange(Range::parse(u"H8"), false);

    const auto shot = view.viewport()->grab();
    const auto image = shot.toImage();
    const int scale = qRound(shot.devicePixelRatio());
    const auto x = [&](int column) { return view.columnViewportPosition(column); };
    const auto y = [&](int row) { return view.rowViewportPosition(row); };
    const auto cellCenter = [&](int row, int column) {
        return QPoint(x(column) + view.columnWidth(column) / 2, y(row) + view.rowHeight(row) / 2);
    };
    const auto crossSection = [&](int boundary, int fixed, bool horizontal) {
        QList<QColor> colors;
        for (int i = -3 * scale; i < 3 * scale; ++i) {
            const int p = boundary * scale + i;
            colors.append(horizontal ? image.pixelColor(fixed * scale, p) : image.pixelColor(p, fixed * scale));
        }
        return colors;
    };
    const auto sharedVertical = crossSection(x(1), cellCenter(0, 0).y(), false);
    QCOMPARE(sharedVertical.count(red), scale);
    QCOMPARE(sharedVertical.count(QColor(Qt::white)), 5 * scale);
    const auto sharedHorizontal = crossSection(y(1), cellCenter(0, 0).x(), true);
    QCOMPARE(sharedHorizontal.count(red), scale);
    QCOMPARE(sharedHorizontal.count(QColor(Qt::white)), 5 * scale);
    const auto acrossHidden = crossSection(x(4), cellCenter(0, 2).y(), false);
    QCOMPARE(acrossHidden.count(red), scale);
    QCOMPARE(acrossHidden.count(QColor(Qt::white)), 5 * scale);

    const auto doubleBorder = crossSection(x(5), cellCenter(2, 5).y(), false);
    QCOMPARE(doubleBorder.count(blue), 2 * scale);
    QCOMPARE(doubleBorder.at(2 * scale), QColor(Qt::white));
    QCOMPARE(doubleBorder.count(grid), 0);

    QCOMPARE(image.pixelColor(QPoint(x(1) - 1, cellCenter(4, 0).y()) * scale), QColor(Qt::white));
    QCOMPARE(image.pixelColor(QPoint(cellCenter(3, 0).x(), y(4) - 1) * scale), QColor(Qt::white));
    const auto mergeRight = crossSection(x(2), cellCenter(4, 2).y(), false);
    QCOMPARE(mergeRight.count(blue), scale);
    QCOMPARE(mergeRight.count(QColor(Qt::white)), 5 * scale);
    const auto mergeBottom = crossSection(y(6), cellCenter(5, 1).x(), true);
    QCOMPARE(mergeBottom.count(blue), scale);

    const auto plainGrid = QPoint(x(6) - 1, cellCenter(1, 5).y()) * scale;
    QCOMPARE(image.pixelColor(plainGrid), grid);
    sheet.gridLines = false;
    view.applyGeometry(sheet);
    const auto withoutGrid = view.viewport()->grab().toImage();
    QCOMPARE(withoutGrid.pixelColor(plainGrid), QColor(Qt::white));
    QCOMPARE(withoutGrid.pixelColor(QPoint(x(1) - 1, cellCenter(0, 0).y()) * scale), red);
}

void SpreadsheetTests::homeFileRoundTrip()
{
    auto book = Workbook::blank();
    auto &sheet = book.sheets[0];
    enter(book, 0, u"A1", u"分类"_s);
    enter(book, 0, u"B1", u"金额"_s);
    enter(book, 0, u"A2", u"保留"_s);
    enter(book, 0, u"A3", u"其他"_s);
    enter(book, 0, u"B2", u"8"_s);
    enter(book, 0, u"B3", u"12"_s);
    sheet.freeze = {1, 1};
    sheet.tables.append({Range::parse(u"A1:B3"), u"Table1"_s, u"TableStyleMedium4"_s});
    sheet.filter = {sheet.tables.first().range, {{0, {u"保留"_s}}}};
    sheet.hiddenRows.insert(2);
    auto style = book.style(0);
    style.rotation = -45;
    style.indent = 2;
    style.doubleUnderline = style.underline = true;
    style.diagonalDown = true;
    style.diagonal = {u"thin"_s, QColor(u"#345347"_s)};
    auto annotated = sheet.cell({1, 1});
    annotated.style = book.registerStyle(style);
    annotated.note = u"金额复核\n第二行"_s;
    annotated.noteAuthor = u"用户"_s;
    sheet.setCell({1, 1}, annotated);
    sheet.conditionalFormats.append({.range = Range::parse(u"B2:B3"), .kind = ConditionalFormat::Kind::Greater, .first = 10});
    sheet.conditionalFormats.append({.range = Range::parse(u"A2:A3"), .kind = ConditionalFormat::Kind::Text, .text = u"保留"_s});
    sheet.conditionalFormats.append({.range = Range::parse(u"D1:D2"), .kind = ConditionalFormat::Kind::ColorScale});
    const QList<ThreadedComment> discussion{
        {.id = u"{11111111-1111-1111-1111-111111111111}"_s,
         .person = u"{22222222-2222-2222-2222-222222222222}"_s, .text = u"请核对"_s, .resolved = true},
        {.id = u"{33333333-3333-3333-3333-333333333333}"_s,
         .person = u"{22222222-2222-2222-2222-222222222222}"_s,
         .parent = u"{11111111-1111-1111-1111-111111111111}"_s, .text = u"已复核"_s}
    };
    sheet.setCell({1, 3}, Cell{.comments = discussion});

    QTemporaryDir dir;
    const auto path = dir.filePath(u"原生功能区.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(reopened.compatibility.values().join(u'、')));
    const auto &again = reopened.sheets.at(0);
    QCOMPARE(again.freeze, sheet.freeze);
    QCOMPARE(again.tables, sheet.tables);
    QCOMPARE(again.filter, sheet.filter);
    QCOMPARE(again.hiddenRows, sheet.hiddenRows);
    auto rules = sheet.conditionalFormats;
    rules[0].originalDifferentialId = 0;
    rules[1].originalDifferentialId = 1;
    QCOMPARE(again.conditionalFormats, rules);
    QCOMPARE(again.cell({1, 1}).note, annotated.note);
    QCOMPARE(again.cell({1, 1}).noteAuthor, annotated.noteAuthor);
    QCOMPARE(again.cell({1, 3}).comments, discussion);
    QVERIFY(!reopened.commentPeople.isEmpty());
    const auto &reopenedStyle = reopened.style(again.cell({1, 1}).style);
    QCOMPARE(reopenedStyle.rotation, -45);
    QCOMPARE(reopenedStyle.indent, 2);
    QVERIFY(reopenedStyle.doubleUnderline && reopenedStyle.diagonalDown);
    QCOMPARE(reopenedStyle.diagonal, style.diagonal);
}

void SpreadsheetTests::homeRibbonCommands()
{
    MainWindow window;
    window.resize(1550, 780);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"=6*7"_s);
    enter(book, 0, u"A2", u"9"_s);
    auto source = book.sheets.at(0).cell({0, 0});
    source.note = u"核对数据"_s;
    source.comments.append({.id = u"comment-test"_s, .person = u"person-test"_s, .text = u"核对数据"_s});
    book.sheets[0].setCell({0, 0}, source);
    QCOMPARE(inputCell(book, source, u"=7*6"_s).comments, source.comments);
    QCOMPARE(inputCell(book, source, u"=7*6"_s).note, source.note);
    editor->setWorkbook(book);
    const auto button = [&](const QString &name) {
        for (auto *item : window.findChildren<QToolButton *>()) {
            if (item->accessibleName() == name)
                return item;
        }
        return static_cast<QToolButton *>(nullptr);
    };
    const auto menuAction = [&](const QString &control, const QString &name) {
        const auto *tool = button(control);
        if (tool && tool->menu()) {
            for (auto *action : tool->menu()->actions()) {
                if (action->text() == name)
                    return action;
            }
        }
        return static_cast<QAction *>(nullptr);
    };
    auto *paste = button(u"粘贴"_s);
    QVERIFY(paste && !paste->icon().isNull() && !paste->icon().pixmap(24, 24).isNull());
    auto *conditional = button(u"条件格式"_s);
    auto *table = button(u"套用表格格式"_s);
    auto *cellStyles = button(u"单元格样式"_s);
    QVERIFY(conditional && table && cellStyles);
    auto *ribbonTabs = window.findChild<QTabBar *>(u"ribbonTabs"_s);
    auto *ribbonPages = window.findChild<QStackedWidget *>(u"ribbonPages"_s);
    QVERIFY(ribbonTabs && ribbonPages);
    QCOMPARE(ribbonTabs->font().pixelSize(), 15);
    auto *home = ribbonPages->currentWidget();
    const auto homeHeight = ribbonPages->height();
    const auto captions = home->findChildren<QLabel *>(u"ribbonCaption"_s);
    QCOMPARE(captions.size(), 1);
    QCOMPARE(captions.first()->text(), u"加载项"_s);
    QVERIFY(homeHeight < 101);
    ribbonTabs->setCurrentIndex(1);
    QCOMPARE(ribbonPages->height(), 101);
    QVERIFY(ribbonPages->currentWidget()->findChildren<QLabel *>(u"ribbonCaption"_s).isEmpty());
    ribbonTabs->setCurrentIndex(0);
    QApplication::processEvents();
    QCOMPARE(ribbonPages->height(), homeHeight);
    for (auto *tool : {conditional, table, cellStyles}) {
        QVERIFY(tool->isVisible() && tool->menu() && !tool->icon().pixmap(16, 16).isNull());
        QCOMPARE(tool->font().pixelSize(), 14);
        QVERIFY(tool->width() >= tool->sizeHint().width());
        QCOMPARE(tool->parentWidget(), conditional->parentWidget());
        QCOMPARE(tool->geometry().left(), conditional->geometry().left());
        QCOMPARE(tool->width(), conditional->width());
    }
    QVERIFY(conditional->geometry().bottom() < table->geometry().top());
    QVERIFY(table->geometry().bottom() < cellStyles->geometry().top());
    QVERIFY(conditional->parentWidget()->width() < 160);
    QComboBox *fontSize = nullptr;
    for (auto *combo : window.findChildren<QComboBox *>()) {
        if (combo->accessibleName() == u"字号")
            fontSize = combo;
    }
    QVERIFY(fontSize && fontSize->findData(10.5) >= 0);
    editor->goTo(u"A1"_s);
    fontSize->lineEdit()->setFocus();
    fontSize->lineEdit()->selectAll();
    QTest::keyClicks(fontSize->lineEdit(), "10.5");
    QTest::keyClick(fontSize->lineEdit(), Qt::Key_Return);
    QCOMPARE(editor->currentStyle().pointSize, 10.5);
    auto *painter = button(u"格式刷"_s);
    QVERIFY(painter);
    painter->click();
    QVERIFY(editor->formatPainterActive());
    const auto destination = view->model()->index(0, 3);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->visualRect(destination).center());
    QVERIFY(!editor->formatPainterActive());
    QCOMPARE(editor->currentStyle().pointSize, 10.5);

    editor->goTo(u"A1"_s);
    editor->copy();
    editor->goTo(u"B1"_s);
    auto *values = menuAction(u"粘贴"_s, u"粘贴值"_s);
    QVERIFY(values);
    values->trigger();
    const auto pasted = editor->workbook().sheets.at(0).cell({0, 1});
    QCOMPARE(pasted.value, Value::numeric(42));
    QVERIFY(pasted.formula.isEmpty());

    editor->goTo(u"A1"_s);
    auto *clear = menuAction(u"清除"_s, u"清除批注和注释"_s);
    QVERIFY(clear);
    clear->trigger();
    QVERIFY(editor->workbook().sheets.at(0).cell({0, 0}).note.isEmpty());
    QVERIFY(editor->workbook().sheets.at(0).cell({0, 0}).comments.isEmpty());
    editor->history()->undo();
    QCOMPARE(editor->workbook().sheets.at(0).cell({0, 0}).note, u"核对数据"_s);
    QCOMPARE(editor->workbook().sheets.at(0).cell({0, 0}).comments.size(), 1);

    editor->goTo(u"A2:C2"_s);
    auto *fill = menuAction(u"填充"_s, u"向右填充"_s);
    QVERIFY(fill);
    fill->trigger();
    QCOMPARE(editor->workbook().sheets.at(0).cell({1, 2}).value, Value::numeric(9));
    auto *sum = menuAction(u"自动求和"_s, u"求和"_s);
    QVERIFY(sum);
    sum->trigger();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"D2"), Value::numeric(27));
    editor->goTo(u"A2:C2"_s);
    auto *scale = menuAction(u"条件格式"_s, u"红黄绿色阶"_s);
    QVERIFY(scale);
    scale->trigger();
    QCOMPARE(editor->workbook().sheets.at(0).conditionalFormats.size(), 1);
    editor->clear(SpreadsheetEditor::ClearMode::Formats);
    QVERIFY(editor->workbook().sheets.at(0).conditionalFormats.isEmpty());
    editor->history()->undo();
    QCOMPARE(editor->workbook().sheets.at(0).conditionalFormats.size(), 1);

    editor->goTo(u"B2"_s);
    auto *freeze = menuAction(u"格式"_s, u"冻结或取消冻结窗格"_s);
    QVERIFY(freeze);
    freeze->trigger();
    QCOMPARE(editor->workbook().sheets.at(0).freeze, (Address{1, 1}));
    const auto panes = view->findChildren<SheetView *>(QString{}, Qt::FindDirectChildrenOnly);
    QCOMPARE(panes.size(), 3);
    view->verticalScrollBar()->setValue(120);
    view->horizontalScrollBar()->setValue(180);
    QApplication::processEvents();
    QVERIFY(std::any_of(panes.cbegin(), panes.cend(), [](const SheetView *pane) {
        return pane->isVisible() && pane->rowViewportPosition(0) == 0 && pane->columnViewportPosition(0) == 0;
    }));
    freeze->trigger();
    QVERIFY(std::none_of(panes.cbegin(), panes.cend(), [](const SheetView *pane) { return pane->isVisible(); }));

    window.resize(850, 640);
    QApplication::processEvents();
    QToolButton *nextPage = nullptr;
    for (auto *tool : window.findChildren<QToolButton *>(u"ribbonScrollRight"_s)) {
        if (tool->isVisible())
            nextPage = tool;
    }
    QVERIFY(nextPage);
    nextPage->click();
    const auto back = window.findChildren<QToolButton *>(u"ribbonScrollLeft"_s);
    QVERIFY(std::any_of(back.cbegin(), back.cend(), [](const QToolButton *tool) { return tool->isVisible(); }));
}

void SpreadsheetTests::insertRibbonCommands()
{
    MainWindow window;
    window.resize(960, 680);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *tabs = window.findChild<QTabBar *>(u"ribbonTabs"_s);
    auto *pages = window.findChild<QStackedWidget *>(u"ribbonPages"_s);
    QVERIFY(editor && view && tabs && pages);
    QCOMPARE(tabs->tabText(1), u"插入"_s);
    tabs->setCurrentIndex(1);
    auto *page = pages->currentWidget();
    const auto button = [page](QStringView name) {
        for (auto *item : page->findChildren<QToolButton *>()) {
            if (item->text() == name)
                return item;
        }
        return static_cast<QToolButton *>(nullptr);
    };
    auto *table = button(u"表格");
    auto *picture = button(u"图片");
    auto *note = button(u"备注");
    auto *formula = button(u"公式");
    auto *addSheet = button(u"新增工作表");
    auto *axes = button(u"行和列");
    for (auto *command : {table, picture, note, formula, addSheet, axes}) {
        QVERIFY(command && command->isVisible() && !command->icon().pixmap(24, 24).isNull());
        QVERIFY(command->width() >= command->sizeHint().width());
    }
    const auto sheetIcon = addSheet->icon().pixmap(64, 64).toImage().convertToFormat(QImage::Format_ARGB32);
    const auto *pixels = reinterpret_cast<const QRgb *>(sheetIcon.constBits());
    const auto *end = pixels + sheetIcon.sizeInBytes() / sizeof(QRgb);
    QVERIFY(std::find(pixels, end, qRgb(52, 83, 71)) != end);
    const auto menuAction = [](QToolButton *control, QStringView label) {
        for (auto *action : control->menu()->actions()) {
            if (action->text() == label)
                return action;
        }
        return static_cast<QAction *>(nullptr);
    };

    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"项目"_s);
    enter(book, 0, u"B1", u"金额"_s);
    enter(book, 0, u"B2", u"12"_s);
    editor->setWorkbook(book);
    QString suggestedRange;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *range = dialog->findChild<QLineEdit *>(u"insertTableRange"_s);
        suggestedRange = range->text();
        range->setText(u"$A$1:$B$3"_s);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        buttons->button(QDialogButtonBox::Ok)->click();
        if (dialog->isVisible())
            dialog->reject();
    });
    QTest::mouseClick(table, Qt::LeftButton);
    QCOMPARE(suggestedRange, u"A1:B2"_s);
    QCOMPARE(editor->workbook().sheets.first().tables.size(), 1);
    QCOMPARE(editor->workbook().sheets.first().tables.first().range.name(), u"A1:B3"_s);
    QVERIFY(editor->workbook().sheets.first().tables.first().header);
    QCOMPARE(editor->workbook().sheets.first().filter.range.name(), u"A1:B3"_s);
    editor->history()->undo();
    QVERIFY(editor->workbook().sheets.first().tables.isEmpty());
    editor->history()->redo();

    editor->goTo(u"B2"_s);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
        dialog->setTextValue(u"价格已核对"_s);
        dialog->accept();
    });
    QTest::mouseClick(note, Qt::LeftButton);
    QCOMPARE(editor->workbook().sheets.first().cell({1, 1}).note, u"价格已核对"_s);
    QTest::mouseClick(formula, Qt::LeftButton);
    QCOMPARE(tabs->tabText(tabs->currentIndex()), u"公式"_s);
    tabs->setCurrentIndex(1);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto imagePath = directory.filePath(u"标记.png"_s);
    const QColor blue(u"#1373ce"_s);
    QImage image(160, 85, QImage::Format_ARGB32);
    image.fill(blue);
    QVERIFY(image.save(imagePath));
    const auto nativeDialogsDisabled = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restoreDialogs = qScopeGuard([&] {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogsDisabled);
    });
    editor->goTo(u"D4"_s);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        dialog->setDirectory(directory.path());
        dialog->selectFile(imagePath);
        QMetaObject::invokeMethod(dialog, "accept");
        if (dialog->isVisible())
            dialog->reject();
    });
    QTest::mouseClick(picture, Qt::LeftButton, Qt::NoModifier, QPoint(12, picture->height() / 2));
    QCOMPARE(editor->workbook().sheets.first().pictures.size(), 1);
    QCOMPARE(editor->workbook().sheets.first().pictures.first().anchor.name(), u"D4"_s);
    const auto painted = view->viewport()->grab();
    const QPoint inside(view->columnViewportPosition(3) + 15, view->rowViewportPosition(3) + 15);
    QCOMPARE(painted.toImage().pixelColor(inside * painted.devicePixelRatio()), blue);

    const auto path = directory.filePath(u"插入.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, editor->workbook(), editor->results(), error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(reopened.compatibility.values().join(u", ")));
    QCOMPARE(reopened.sheets.first().tables, editor->workbook().sheets.first().tables);
    QCOMPARE(reopened.sheets.first().cell({1, 1}).note, u"价格已核对"_s);
    QCOMPARE(reopened.sheets.first().pictures.size(), 1);
    const auto &saved = reopened.sheets.first().pictures.first();
    QCOMPARE(saved.anchor.name(), u"D4"_s);
    QCOMPARE(saved.name, u"标记.png"_s);
    QCOMPARE(saved.size, QSize(160, 85));
    QCOMPARE(saved.image.pixelColor(10, 10), blue);

    auto *insertRow = menuAction(axes, u"插入行");
    auto *deletePicture = menuAction(picture, u"按锚点单元格删除图片");
    QVERIFY(insertRow && deletePicture);
    insertRow->trigger();
    QCOMPARE(editor->workbook().sheets.first().pictures.first().anchor.name(), u"D5"_s);
    editor->goTo(u"D5"_s);
    deletePicture->trigger();
    QVERIFY(editor->workbook().sheets.first().pictures.isEmpty());
    editor->history()->undo();
    QCOMPARE(editor->workbook().sheets.first().pictures.size(), 1);

    reopened.protectedDocument = true;
    editor->setWorkbook(reopened);
    QVERIFY(!table->isEnabled() && !picture->isEnabled() && !note->isEnabled() && !axes->isEnabled());
    QVERIFY(formula->isEnabled());
}

void SpreadsheetTests::dataRibbonCommands()
{
    MainWindow window;
    window.resize(1280, 720);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *tabs = window.findChild<QTabBar *>(u"ribbonTabs"_s);
    auto *pages = window.findChild<QStackedWidget *>(u"ribbonPages"_s);
    QVERIFY(editor && view && tabs && pages);
    QCOMPARE(tabs->tabText(3), u"数据"_s);
    tabs->setCurrentIndex(3);
    const auto button = [&](QStringView text) {
        for (auto *item : pages->currentWidget()->findChildren<QToolButton *>()) {
            if (item->text() == text)
                return item;
        }
        return static_cast<QToolButton *>(nullptr);
    };
    auto *sort = button(u"自定义排序");
    auto *duplicates = button(u"删除重复项");
    auto *chart = button(u"图表");
    auto *edit = button(u"编辑图表");
    QVERIFY(sort && duplicates && chart && edit);
    QVERIFY(!edit->isEnabled());

    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"地区"_s);
    enter(book, 0, u"B1", u"销量"_s);
    enter(book, 0, u"A2", u"B"_s);
    enter(book, 0, u"B2", u"12"_s);
    enter(book, 0, u"A3", u"A"_s);
    enter(book, 0, u"B3", u"=2+1"_s);
    enter(book, 0, u"A4", u"A"_s);
    enter(book, 0, u"B4", u"1"_s);
    editor->setWorkbook(book);
    editor->goTo(u"A1:B4"_s);
    const auto modal = [&](auto fill) {
        QTimer::singleShot(0, &window, [fill] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            Q_ASSERT(dialog);
            fill(dialog);
            auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            if (ok->isEnabled())
                ok->click();
            else
                dialog->reject();
        });
    };
    modal([](QDialog *dialog) {
        auto *second = dialog->findChild<QComboBox *>(u"sortSecondaryColumn"_s);
        second->setCurrentIndex(second->findData(1));
    });
    sort->click();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B2"), Value::numeric(1));
    QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value.display(), u"地区"_s);
    editor->goTo(u"A1:B4"_s);
    modal([](QDialog *dialog) {
        dialog->findChild<QListWidget *>(u"duplicateColumns"_s)->item(1)->setCheckState(Qt::Unchecked);
    });
    duplicates->click();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B3"), Value::numeric(12));
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B4"), Value{});
    editor->history()->undo();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B3"), Value::numeric(3));

    editor->goTo(u"A1:B4"_s);
    modal([](QDialog *dialog) {
        dialog->findChild<QLineEdit *>(u"chartTitle"_s)->setText(u"地区销量"_s);
        dialog->findChild<QLineEdit *>(u"chartAnchor"_s)->setText(u"D2"_s);
    });
    QTest::mouseClick(chart, Qt::LeftButton, Qt::NoModifier, QPoint(12, chart->height() / 2));
    QCOMPARE(editor->workbook().sheets.first().charts.size(), 1);
    QCOMPARE(editor->workbook().sheets.first().charts.first().title, u"地区销量"_s);
    auto *model = static_cast<SheetModel *>(view->model());
    QCOMPARE(model->chartData(0).first().values.at(1), Value::numeric(3));
    const auto position = view->cellRectInViewport({1, 3}).topLeft();
    const auto image = view->viewport()->grab(QRect(position + QPoint(0, 55), QSize(420, 185))).toImage().convertToFormat(QImage::Format_ARGB32);
    const auto *pixels = reinterpret_cast<const QRgb *>(image.constBits());
    const auto *end = pixels + image.sizeInBytes() / sizeof(QRgb);
    QVERIFY(std::find(pixels, end, chartColor(0).rgb()) != end);

    editor->goTo(u"B3"_s);
    auto *input = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(input);
    input->setFocus();
    input->selectAll();
    QTest::keyClicks(input, "=6*4");
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(model->chartData(0).first().values.at(1), Value::numeric(24));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, position + QPoint(35, 30));
    QVERIFY(edit->isEnabled());
    modal([](QDialog *dialog) {
        auto *kind = dialog->findChild<QComboBox *>(u"chartType"_s);
        kind->setCurrentIndex(kind->findData(int(ChartKind::Line)));
    });
    edit->click();
    QCOMPARE(editor->workbook().sheets.first().charts.first().kind, ChartKind::Line);
    QTest::keyClick(view, Qt::Key_Delete);
    QVERIFY(editor->workbook().sheets.first().charts.isEmpty());
    editor->history()->undo();
    QCOMPARE(editor->workbook().sheets.first().charts.size(), 1);
}

void SpreadsheetTests::expandedDataTools()
{
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"Region"_s);
    enter(book, 0, u"A2", u"North"_s);
    enter(book, 0, u"A3", u"South"_s);
    enter(book, 0, u"A4", u"Northeast"_s);
    enter(book, 0, u"B1", u"Amount"_s);
    enter(book, 0, u"B2", u"10"_s);
    enter(book, 0, u"B3", u"22"_s);
    enter(book, 0, u"B4", u"20"_s);
    enter(book, 0, u"F1", u"00123,值"_s);
    enter(book, 0, u"H1", u"Yes"_s);
    enter(book, 0, u"H2", u"No"_s);
    auto &sheet = book.sheets[0];
    sheet.filter.range = Range::parse(u"A1:B4");
    sheet.filter.conditions[0] = {.criteria = {{u"equal"_s, u"North*"_s}}};
    sheet.filter.conditions[1] = {.criteria = {{u"greaterThanOrEqual"_s, u"10"_s}, {u"lessThanOrEqual"_s, u"20"_s}}};
    sheet.validations = {
        {.range = Range::parse(u"D2:E2"), .type = u"whole"_s, .first = u"1"_s, .second = u"20"_s},
        {.range = Range::parse(u"D4"), .type = u"list"_s, .first = u"$H$1:$H$2"_s, .prompt = u"Choose an option"_s,
         .showPrompt = true},
        {.range = Range::parse(u"E4:E5"), .type = u"custom"_s, .first = u"E4>B4"_s},
    };
    const auto values = calculate(book);
    QCOMPARE(filteredRows(sheet, values, 0), QSet<int>{2});
    const auto options = validationOptions(book, values, 0, sheet.validations.at(1), Address::parse(u"D4"));
    QVERIFY(options);
    QCOMPARE(*options, (QStringList{u"Yes"_s, u"No"_s}));
    auto candidate = book;
    enter(candidate, 0, u"E4", u"19"_s);
    const auto checked = Address::parse(u"E4");
    QVERIFY(!validCellValue(candidate, calculate(candidate), 0, sheet.validations.at(2), checked, Value::numeric(19)));
    enter(candidate, 0, u"E4", u"21"_s);
    QVERIFY(validCellValue(candidate, calculate(candidate), 0, sheet.validations.at(2), checked, Value::numeric(21)));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(u"data-tools.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, values, error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(reopened.compatibility.values().join(u", ")));
    QVERIFY(reopened.sheets.first().filter == sheet.filter);
    QVERIFY(reopened.sheets.first().validations == sheet.validations);
    QCOMPARE(filteredRows(reopened.sheets.first(), calculate(reopened), 0), QSet<int>{2});

    SpreadsheetEditor editor;
    editor.show();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    editor.setWorkbook(reopened);
    auto *view = editor.findChild<SheetView *>();
    QVERIFY(view);
    view->selectRange(Range::parse(u"A1:B4"));
    editor.copy();
    const auto clipboard = QApplication::clipboard()->text();
    QVERIFY(clipboard.contains(u"North"));
    QVERIFY(clipboard.contains(u"Northeast"));
    QVERIFY(!clipboard.contains(u"South"));

    view->selectRange(Range::parse(u"D2"));
    QApplication::clipboard()->setText(u"15\tbad"_s);
    bool blocked = false;
    QTimer dismissAlert;
    connect(&dismissAlert, &QTimer::timeout, &editor, [&] {
        if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            blocked = dialog->icon() == QMessageBox::Warning;
            dialog->accept();
        }
    });
    dismissAlert.start(1);
    editor.paste();
    dismissAlert.stop();
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"D2")).value, Value{});
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"E2")).value, Value{});
    QVERIFY(blocked);
    QApplication::clipboard()->setText(u"15\t18"_s);
    editor.paste();
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"D2")).value, Value::numeric(15));
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"E2")).value, Value::numeric(18));

    view->selectRange(Range::parse(u"F1"));
    bool splitDialog = false;
    QTimer::singleShot(0, &editor, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            splitDialog = dialog->windowTitle() == uiText(u"分列");
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            if (buttons)
                buttons->button(QDialogButtonBox::Ok)->click();
            else
                dialog->reject();
        }
    });
    editor.splitColumn();
    QVERIFY(splitDialog);
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"F1")).value, Value::string(u"00123"_s));
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"G1")).value, Value::string(u"值"_s));
    editor.history()->undo();
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"F1")).value, Value::string(u"00123,值"_s));
    QCOMPARE(editor.workbook().sheets.first().cell(Address::parse(u"G1")).value, Value{});
}

void SpreadsheetTests::chartFileRoundTrip()
{
    auto book = Workbook::blank();
    QVERIFY(book.renameSheet(0, u"月度汇总"_s));
    enter(book, 0, u"A1", u"月份"_s);
    enter(book, 0, u"B1", u"收入"_s);
    enter(book, 0, u"A2", u"1"_s);
    enter(book, 0, u"A3", u"2"_s);
    enter(book, 0, u"B2", u"8"_s);
    enter(book, 0, u"B3", u"=B2*2"_s);
    auto &sheet = book.sheets[0];
    QImage picture(16, 10, QImage::Format_RGB32);
    picture.fill(Qt::blue);
    sheet.pictures.append({{0, 4}, {}, picture.size(), u"示意图"_s, picture});
    for (int index = 0; index < int(ChartKinds.size()); ++index) {
        SheetChart chart;
        chart.kind = ChartKinds[index];
        chart.source = Range::parse(u"A1:B3");
        chart.anchor = {index * 11 + 1, 2};
        chart.offset = {3, 4};
        chart.title = chartKindName(chart.kind).toString();
        sheet.charts.append(chart);
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(u"原生图表.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    QVERIFY(parts.value(u"xl/charts/chart1.xml"_s).contains("!$B$2:$B$3</c:f>"));
    QVERIFY(parts.value(u"xl/drawings/_rels/drawing1.xml.rels"_s).contains("../media/image1.png"));
    QVERIFY(parts.value(u"xl/drawings/_rels/drawing1.xml.rels"_s).contains("../charts/chart8.xml"));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(QStringList(reopened.compatibility.values()).join(u'、')));
    QCOMPARE(reopened.sheets.first().pictures.size(), 1);
    const auto &charts = reopened.sheets.first().charts;
    QCOMPARE(charts.size(), sheet.charts.size());
    const auto values = calculate(reopened);
    for (int index = 0; index < charts.size(); ++index) {
        QCOMPARE(charts.at(index).kind, ChartKinds[index]);
        QCOMPARE(charts.at(index).title, sheet.charts.at(index).title);
        QCOMPARE(charts.at(index).anchor, sheet.charts.at(index).anchor);
        QCOMPARE(charts.at(index).offset, sheet.charts.at(index).offset);
        QCOMPARE(charts.at(index).size, sheet.charts.at(index).size);
        const auto data = resolveChartData(reopened, values, 0, charts.at(index));
        QCOMPARE(data.size(), 1);
        QCOMPARE(data.first().values.at(1), Value::numeric(16));
    }
    QVERIFY(reopened.renameSheet(0, u"更新后"_s));
    QCOMPARE(reopened.shiftSheet(0, Sheet::Axis::Row, 0, 1), Sheet::ShiftResult::Changed);
    const auto &moved = reopened.sheets.first().charts.first();
    QCOMPARE(moved.bindings.first().values.sheet, u"更新后"_s);
    QCOMPARE(moved.bindings.first().values.range.name(), u"B3:B4"_s);
    QCOMPARE(moved.anchor.row, 2);
    enter(reopened, 0, u"B3", u"10"_s);
    QCOMPARE(resolveChartData(reopened, calculate(reopened), 0, moved).first().values.at(1), Value::numeric(20));
}

void SpreadsheetTests::chartAndPrintSettingsRoundTrip()
{
    auto book = Workbook::blank();
    QVERIFY(book.renameSheet(0, u"Report"_s));
    QVERIFY(book.addSheet(u"Source '26"_s) == 1);
    book.active = 0;
    enter(book, 0, u"A1", u"Quarter"_s);
    enter(book, 1, u"A1", u"January"_s);
    enter(book, 1, u"A2", u"February"_s);
    enter(book, 1, u"B1", u"10"_s);
    enter(book, 1, u"B2", u"22"_s);
    enter(book, 1, u"C1", u"Rate"_s);
    enter(book, 1, u"C2", u"0.25"_s);
    enter(book, 1, u"C3", u"0.5"_s);
    auto &sheet = book.sheets[0];
    sheet.defaultColumnWidth = 70;
    sheet.defaultRowHeight = 22;
    sheet.hiddenRows.insert(1);
    sheet.hiddenColumns.insert(2);
    auto styled = sheet.cell({0, 0});
    CellStyle style;
    style.background = Qt::cyan;
    styled.style = book.registerStyle(style);
    sheet.setCell({0, 0}, styled);
    QImage image(12, 12, QImage::Format_RGB32);
    image.fill(Qt::blue);
    sheet.pictures.append({{2, 1}, {4, 4}, image.size(), u"Image"_s, image});

    SheetChart chart;
    chart.anchor = {8, 0};
    chart.title = u"Revenue and rate"_s;
    chart.categoryAxis.title = u"Month"_s;
    chart.categoryAxis.reversed = true;
    chart.valueAxis.title = u"Revenue"_s;
    chart.valueAxis.minimum = 0;
    chart.valueAxis.maximum = 30;
    chart.secondaryAxis.title = u"Rate"_s;
    chart.secondaryAxis.minimum = 0;
    chart.secondaryAxis.maximum = 1;
    chart.labels = {true, false, false, false};
    ChartBinding revenue;
    revenue.name = u"Revenue"_s;
    revenue.categories = {u"Source '26"_s, Range::parse(u"A1:A2")};
    revenue.values = {u"Source '26"_s, Range::parse(u"B1:B2")};
    ChartBinding rate = revenue;
    rate.name.clear();
    rate.title = {u"Source '26"_s, Range::parse(u"C1")};
    rate.values.range = Range::parse(u"C2:C3");
    rate.line = true;
    rate.secondary = true;
    rate.labels = ChartLabels{false, true, true, false, ChartLabelPosition::Right};
    chart.bindings = {rate, revenue};
    sheet.charts.append(chart);
    auto pie = chart;
    pie.kind = ChartKind::Pie;
    pie.anchor = {10, 6};
    pie.labels = {true, false, false, true};
    pie.bindings = {revenue};
    sheet.charts.append(pie);

    sheet.print.areas = {Range::parse(u"A1:E8"), Range::parse(u"G2:H3")};
    sheet.print.titles = {{{{0, 0}, {0, MaxColumns - 1}}, true}, {{{0, 0}, {MaxRows - 1, 0}}, false}};
    sheet.print.rowBreaks = {{4, 0, MaxColumns - 1}};
    sheet.print.columnBreaks = {{3, 0, MaxRows - 1}};
    sheet.print.setup = {{u"paperSize"_s, u"9"_s}, {u"orientation"_s, u"landscape"_s}, {u"scale"_s, u"100"_s}};
    const QSizeF paper(270, 180);
    const auto plan = paginateSheetPrint(sheet, {}, paper);
    QCOMPARE(plan.pages.size(), 5);
    QCOMPARE(plan.titleRows.first().index, 0);
    QCOMPARE(plan.titleColumns.first().index, 0);
    QCOMPARE(plan.pages.at(0).rows.first().index, 2);
    QCOMPARE(plan.pages.at(1).rows.first().index, 4);
    QCOMPARE(plan.pages.at(2).columns.first().index, 3);
    QCOMPARE(plan.pages.last().columns.first().index, 6);
    QCOMPARE(sheetPageLayout(sheet.print).orientation(), QPageLayout::Landscape);
    auto fitSheet = sheet;
    fitSheet.print.areas.removeLast();
    fitSheet.print.pageProperties.insert(u"fitToPage"_s, u"1"_s);
    fitSheet.print.setup.insert(u"fitToWidth"_s, u"1"_s);
    fitSheet.print.setup.insert(u"fitToHeight"_s, u"1"_s);
    const auto fitted = paginateSheetPrint(fitSheet, {}, QSizeF(180, 100));
    QCOMPARE(fitted.pages.size(), 1);
    QVERIFY(fitted.scale < 1);
    const auto filtered = paginateSheetPrint(sheet, {2}, paper);
    QCOMPARE(filtered.pages.at(0).rows.first().index, 3);

    const auto values = calculate(book);
    QImage rendered(paper.toSize(), QImage::Format_RGB32);
    rendered.fill(Qt::white);
    QPainter painter(&rendered);
    paintSheetPrintPage(painter, book, values, plan, 0, paper, {});
    painter.end();
    QCOMPARE(rendered.pixelColor(8, 8), QColor(Qt::cyan));
    QCOMPARE(rendered.pixelColor(77, 27), QColor(Qt::blue));

    QString error;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(u"chart-and-print.xlsx"_s);
    QVERIFY2(writeXlsx(path, book, values, error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    QVERIFY(parts.value(u"xl/charts/chart1.xml"_s).contains("<c:lineChart>"));
    QVERIFY(parts.value(u"xl/charts/chart1.xml"_s).contains("!$C$2:$C$3</c:f>"));
    QVERIFY(parts.value(u"xl/charts/chart2.xml"_s).contains("<c:showPercent val=\"1\"/>"));
    QVERIFY(parts.value(u"xl/workbook.xml"_s).contains("_xlnm.Print_Titles"));
    QVERIFY(parts.value(u"xl/worksheets/sheet1.xml"_s).contains("<brk id=\"4\""));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(reopened.compatibility.values().join(u'、')));
    const auto &opened = reopened.sheets.at(0);
    QCOMPARE(opened.print, sheet.print);
    QCOMPARE(opened.pictures.size(), 1);
    QCOMPARE(opened.charts.size(), 2);
    QCOMPARE(opened.charts.first().categoryAxis, chart.categoryAxis);
    QCOMPARE(opened.charts.first().valueAxis, chart.valueAxis);
    QCOMPARE(opened.charts.first().secondaryAxis, chart.secondaryAxis);
    QCOMPARE(opened.charts.first().labels, chart.labels);
    QCOMPARE(opened.charts.first().bindings.first().labels, rate.labels);
    QVERIFY(opened.charts.first().bindings.first().secondary);
    QCOMPARE(opened.charts.first().bindings.first().values, rate.values);
    QCOMPARE(opened.charts.last().labels, pie.labels);
    const auto data = resolveChartData(reopened, calculate(reopened), 0, opened.charts.first());
    QCOMPARE(data.first().name, u"Rate"_s);
    QCOMPARE(data.first().values.at(1), Value::numeric(.5));
    QCOMPARE(data.last().values.at(1), Value::numeric(22));
    const auto reopenedPlan = paginateSheetPrint(opened, {}, paper);
    QCOMPARE(reopenedPlan.titleRows, plan.titleRows);
    QCOMPARE(reopenedPlan.titleColumns, plan.titleColumns);
    QCOMPARE(reopenedPlan.pages, plan.pages);
    QCOMPARE(reopened.shiftSheet(0, Sheet::Axis::Row, 2, 1), Sheet::ShiftResult::Changed);
    QCOMPARE(reopened.sheets.at(0).print.rowBreaks.first().index, 5);
}

void SpreadsheetTests::pageSetupAndPreviewCommands()
{
    MainWindow window;
    window.resize(1280, 720);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    QVERIFY(editor && view);
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"Month"_s);
    enter(book, 0, u"B1", u"Revenue"_s);
    enter(book, 0, u"A2", u"Jan"_s);
    enter(book, 0, u"B2", u"5"_s);
    enter(book, 0, u"B3", u"8"_s);
    SheetChart chart;
    chart.anchor = {8, 0};
    chart.source = Range::parse(u"A1:B3");
    book.sheets[0].charts.append(chart);
    editor->setWorkbook(book);
    view->selectChart(0);
    const auto button = [](QDialog *parent, QStringView name) -> QPushButton * {
        for (auto *item : parent->findChildren<QPushButton *>()) {
            if (item->text() == name)
                return item;
        }
        return nullptr;
    };
    QTimer::singleShot(0, &window, [&] {
        auto *outer = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!outer)
            return;
        if (auto *series = button(outer, u"编辑数据系列")) {
            QTimer::singleShot(0, outer, [] {
                if (auto *inner = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    auto *table = inner->findChild<QTableWidget *>(u"chartSeriesTable"_s);
                    if (table && table->rowCount() == 1) {
                        table->item(0, 0)->setText(u"New name"_s);
                        table->item(0, 1)->setText({});
                        table->item(0, 2)->setText(u"A2:A3"_s);
                        table->item(0, 3)->setText(u"B2:B3"_s);
                        inner->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                    }
                    if (inner->result() != QDialog::Accepted)
                        inner->reject();
                }
            });
            series->click();
        }
        if (auto *buttons = outer->findChild<QDialogButtonBox *>())
            buttons->button(QDialogButtonBox::Ok)->click();
        if (outer->result() != QDialog::Accepted)
            outer->reject();
    });
    editor->editChart();
    QCOMPARE(editor->workbook().sheets.first().charts.first().bindings.value(0).name, u"New name"_s);

    editor->goTo(u"A1:B3"_s);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        for (const auto &[id, value] : {std::pair{u"printAreas", u"A1:E8, G2:H3"}, {u"printRepeatRows", u"1"},
                                        {u"printRepeatColumns", u"A"}, {u"printRowBreaks", u"5"}, {u"printColumnBreaks", u"D"}}) {
            if (auto *input = dialog->findChild<QLineEdit *>(QString(id)))
                input->setText(QString(value));
        }
        if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
            buttons->button(QDialogButtonBox::Ok)->click();
        if (dialog->result() != QDialog::Accepted)
            dialog->reject();
    });
    editor->editPrintSetup();
    QCOMPARE(editor->workbook().sheets.first().print.areas.size(), 2);
    QCOMPARE(editor->workbook().sheets.first().print.titles.size(), 2);
    QCOMPARE(editor->workbook().sheets.first().print.rowBreaks.first().index, 4);
    editor->history()->undo();
    QVERIFY(editor->workbook().sheets.first().print.areas.isEmpty());
    editor->history()->redo();

    int savedPages = 0;
    int selectedPages = 0;
    int currentPage = 0;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *scope = dialog->findChild<QComboBox *>(u"printPreviewScope"_s);
        auto *page = dialog->findChild<QSpinBox *>(u"printPreviewPage"_s);
        if (scope && page) {
            savedPages = page->maximum();
            if (auto *next = button(dialog, u"下一页"))
                next->click();
            currentPage = page->value();
            scope->setCurrentIndex(1);
            selectedPages = page->maximum();
        }
        dialog->reject();
    });
    editor->showPrintPreview();
    QCOMPARE(savedPages, 5);
    QCOMPARE(currentPage, 2);
    QCOMPARE(selectedPages, 1);
}

void SpreadsheetTests::viewRibbonCommands()
{
    MainWindow window;
    window.resize(1040, 720);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *tabs = window.findChild<QTabBar *>(u"ribbonTabs"_s);
    auto *sheets = window.findChild<QTabBar *>(u"sheetTabs"_s);
    auto *pages = window.findChild<QStackedWidget *>(u"ribbonPages"_s);
    auto *strip = window.findChild<QWidget *>(u"formulaStrip"_s);
    auto *statusZoom = window.findChild<QToolButton *>(u"sheetZoomButton"_s);
    auto *input = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(editor && view && tabs && sheets && pages && strip && statusZoom && input);
    QCOMPARE(tabs->tabText(4), u"视图"_s);
    tabs->setCurrentIndex(4);
    const auto control = [page = pages->currentWidget()](QStringView text, auto *type) {
        for (auto *widget : page->findChildren<decltype(type)>()) {
            if (widget->text() == text)
                return widget;
        }
        return type;
    };
    auto *gridLines = control(u"网格线", static_cast<QCheckBox *>(nullptr));
    auto *headings = control(u"行列标题", static_cast<QCheckBox *>(nullptr));
    auto *formulaBar = control(u"编辑栏", static_cast<QCheckBox *>(nullptr));
    auto *formulas = control(u"显示公式", static_cast<QCheckBox *>(nullptr));
    auto *freeze = control(u"冻结窗格", static_cast<QToolButton *>(nullptr));
    auto *reset = control(u"100%", static_cast<QToolButton *>(nullptr));
    auto *fit = control(u"缩放到选区", static_cast<QToolButton *>(nullptr));
    QVERIFY(gridLines && headings && formulaBar && formulas && freeze && reset && fit);
    QVERIFY(gridLines->isChecked() && headings->isChecked() && formulaBar->isChecked());

    auto book = Workbook::blank();
    QVERIFY(book.addSheet(u"第二张表"_s) == 1);
    book.active = 0;
    book.sheets[0].columnWidths.insert(4, 235);
    book.sheets[0].rowHeights.insert(10, 43);
    book.sheets[0].hiddenRows.insert(11);
    book.sheets[0].hiddenColumns.insert(5);
    editor->setWorkbook(book);
    editor->goTo(u"B2"_s);
    input->setFocus();
    QTest::keyClicks(input, "=6*7");
    formulaBar->click();
    QVERIFY(strip->isHidden());
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B2"), Value::numeric(42));
    formulas->click();
    QCOMPARE(view->model()->index(1, 1).data().toString(), u"=6*7"_s);
    gridLines->click();
    QVERIFY(!editor->workbook().sheets.first().gridLines);

    const auto freezeAction = [&](QStringView label) {
        for (auto *action : freeze->menu()->actions()) {
            if (action->text() == label)
                return action;
        }
        return static_cast<QAction *>(nullptr);
    };
    auto *firstRow = freezeAction(u"冻结首行");
    auto *firstColumn = freezeAction(u"冻结首列");
    QVERIFY(firstRow && firstColumn);
    firstRow->trigger();
    QCOMPARE(editor->workbook().sheets.first().freeze, (Address{1, 0}));
    firstColumn->trigger();
    QCOMPARE(editor->workbook().sheets.first().freeze, (Address{0, 1}));
    auto *unfreeze = freezeAction(u"取消冻结窗格");
    QVERIFY(unfreeze);
    unfreeze->trigger();
    QCOMPARE(editor->workbook().sheets.first().freeze, (Address{0, 0}));
    editor->goTo(u"C3"_s);
    auto *freezeAtSelection = freezeAction(u"冻结窗格");
    QVERIFY(freezeAtSelection);
    freezeAtSelection->trigger();
    QCOMPARE(editor->workbook().sheets.first().freeze, (Address{2, 2}));
    headings->click();
    QVERIFY(view->horizontalHeader()->isHidden() && view->verticalHeader()->isHidden());
    const auto panes = view->findChildren<SheetView *>(QString{}, Qt::FindDirectChildrenOnly);
    QCOMPARE(panes.size(), 3);
    for (auto *pane : panes)
        QVERIFY(pane->horizontalHeader()->isHidden() && pane->verticalHeader()->isHidden());
    view->verticalScrollBar()->setValue(150);
    view->horizontalScrollBar()->setValue(200);
    auto *corner = panes.last();
    const auto frozen = corner->visualRect(view->model()->index(1, 1));
    QVERIFY(corner->viewport()->rect().contains(frozen.center()));
    QTest::mouseClick(corner->viewport(), Qt::LeftButton, Qt::NoModifier, frozen.center());
    QCOMPARE(view->currentAddress(), (Address{1, 1}));

    editor->goTo(u"D10:I20"_s);
    fit->click();
    QCOMPARE(view->selectedRange(), Range::parse(u"D10:I20"));
    QVERIFY(view->viewport()->rect().contains(view->cellRectInViewport(Address::parse(u"D10"))));
    QVERIFY(view->viewport()->rect().contains(view->cellRectInViewport(Address::parse(u"I20"))));
    reset->click();
    QCOMPARE(statusZoom->text(), u"100%"_s);
    const auto zoom = [&](QToolButton *button, int percent) {
        QTimer::singleShot(0, &window, [percent] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            Q_ASSERT(dialog);
            for (auto *radio : dialog->findChildren<QRadioButton *>()) {
                if (radio->text() == u"自定义")
                    radio->setChecked(true);
            }
            dialog->findChild<QSpinBox *>(u"viewZoomPercent"_s)->setValue(percent);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        button->click();
    };
    zoom(statusZoom, 325);
    QCOMPARE(editor->workbook().sheets.first().zoom, 325);
    QCOMPARE(statusZoom->text(), u"325%"_s);
    sheets->setCurrentIndex(1);
    QVERIFY(headings->isChecked() && gridLines->isChecked() && !formulas->isChecked());
    QVERIFY(!view->horizontalHeader()->isHidden() && strip->isHidden());
    QCOMPARE(statusZoom->text(), u"100%"_s);
    sheets->setCurrentIndex(0);
    QVERIFY(!headings->isChecked() && !gridLines->isChecked() && formulas->isChecked());
    QCOMPARE(statusZoom->text(), u"325%"_s);
    formulaBar->click();
    QVERIFY(!strip->isHidden());

    QTemporaryDir dir;
    const auto path = dir.filePath(u"视图设置.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, editor->workbook(), editor->results(), error), qPrintable(error));
    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(reopened.compatibility.values().join(u'、')));
    editor->setWorkbook(reopened);
    QCOMPARE(editor->workbook().sheets.first().freeze, (Address{2, 2}));
    QCOMPARE(statusZoom->text(), u"325%"_s);
    QVERIFY(!headings->isChecked() && !gridLines->isChecked() && formulas->isChecked());
    QCOMPARE(view->model()->index(1, 1).data().toString(), u"=6*7"_s);
}

void SpreadsheetTests::formulaRibbonCommands()
{
    MainWindow window;
    window.resize(1550, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *tabs = window.findChild<QTabBar *>(u"ribbonTabs"_s);
    auto *pages = window.findChild<QStackedWidget *>(u"ribbonPages"_s);
    auto *input = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(editor && view && tabs && pages && input);
    QCOMPARE(tabs->tabText(2), u"公式"_s);
    tabs->setCurrentIndex(2);
    auto *page = pages->currentWidget();
    const auto button = [page](QStringView name) {
        for (auto *item : page->findChildren<QToolButton *>()) {
            if (item->text() == name)
                return item;
        }
        return static_cast<QToolButton *>(nullptr);
    };
    auto *insert = button(u"插入函数");
    auto *recent = button(u"最近使用");
    auto *sum = button(u"自动求和");
    auto *finance = button(u"财务");
    auto *trace = button(u"追踪引用单元格");
    auto *dependents = button(u"追踪从属单元格");
    auto *remove = button(u"删除箭头");
    auto *show = button(u"显示公式");
    auto *check = button(u"错误检查");
    auto *sheetCalc = button(u"计算工作表");
    auto *bookCalc = button(u"立即计算");
    for (auto *command : {insert, recent, sum, finance, trace, dependents, remove, show, check, sheetCalc, bookCalc})
        QVERIFY(command && !command->icon().pixmap(24, 24).isNull());
    QVERIFY(sum->menu() && recent->menu() && finance->menu());
    QCOMPARE(finance->menu()->actions().first()->data().toString(), u"PMT"_s);

    auto book = Workbook::blank();
    book.sheets.append(Sheet(u"季度一"_s));
    enter(book, 0, u"A1", u"7"_s);
    enter(book, 0, u"A2", u"3"_s);
    enter(book, 0, u"B2", u"=SUM(A1:A2)"_s);
    enter(book, 0, u"C2", u"=B2+1"_s);
    enter(book, 0, u"D2", u"=1/0"_s);
    enter(book, 0, u"G4", u"='季度一'!A2"_s);
    enter(book, 1, u"A2", u"20"_s);
    editor->setWorkbook(book);
    editor->goTo(u"C5"_s);
    QString choice;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *search = dialog->findChild<QLineEdit *>(u"functionSearch"_s);
        auto *list = dialog->findChild<QListWidget *>(u"functionChoices"_s);
        search->setText(u"绝对值"_s);
        if (list->count() == 1 && list->currentItem())
            choice = list->currentItem()->data(Qt::UserRole).toString();
        dialog->accept();
    });
    QTest::mouseClick(insert, Qt::LeftButton);
    QCOMPARE(choice, u"ABS"_s);
    QCOMPARE(input->text(), u"=ABS()"_s);
    QCOMPARE(input->cursorPosition(), 5);
    QTest::keyClicks(input, "-9");
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"C5"), Value::numeric(9));
    recent->menu()->popup(recent->mapToGlobal(QPoint(0, recent->height())));
    QCOMPARE(recent->menu()->actions().first()->data().toString(), u"ABS"_s);
    recent->menu()->hide();

    editor->goTo(u"A3"_s);
    sum->menu()->actions().at(1)->trigger();
    QCOMPARE(result(editor->workbook(), editor->results(), 0, u"A3"), Value::numeric(5));
    QCOMPARE(editor->recentFunctions().first(), u"AVERAGE"_s);
    show->click();
    QCOMPARE(view->model()->index(1, 1).data(Qt::DisplayRole).toString(), u"=SUM(A1:A2)"_s);
    show->click();
    QCOMPARE(view->model()->index(1, 1).data(Qt::DisplayRole).toString(), u"10"_s);

    const auto hasArrow = [view] {
        const auto frame = view->viewport()->grab();
        const auto image = frame.toImage();
        const auto scale = frame.devicePixelRatio();
        const QPoint bottomRight(view->columnViewportPosition(4), view->rowViewportPosition(3));
        const auto bounds = QRect(QPoint(0, 0), bottomRight * scale).intersected(image.rect());
        for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
            for (int x = bounds.left(); x <= bounds.right(); ++x) {
                if (image.pixelColor(x, y) == QColor(u"#2367aa"_s))
                    return true;
            }
        }
        return false;
    };
    editor->goTo(u"B2"_s);
    trace->click();
    QVERIFY(hasArrow());
    remove->click();
    QVERIFY(!hasArrow());
    dependents->click();
    QVERIFY(hasArrow());
    remove->click();

    const auto visitLocation = [&](QToolButton *command) {
        QString entry;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *list = dialog->findChild<QListWidget *>(u"formulaLocations"_s);
            if (list->count() == 1 && list->currentItem())
                entry = list->currentItem()->text();
            dialog->accept();
        });
        command->click();
        return entry;
    };
    QVERIFY(visitLocation(check).startsWith(u"D2　#DIV/0!"));
    QCOMPARE(view->currentAddress().name(), u"D2"_s);
    editor->goTo(u"G4"_s);
    QCOMPARE(visitLocation(trace), u"季度一!A2"_s);
    QCOMPARE(editor->workbook().active, 1);
    QCOMPARE(view->currentAddress().name(), u"A2"_s);

    QSignalSpy status(editor, &SpreadsheetEditor::notice);
    sheetCalc->click();
    bookCalc->click();
    QCOMPARE(status.count(), 2);
    QVERIFY(status.at(0).first().toString().contains(u"季度一"));
    QCOMPARE(status.at(1).first().toString(), u"工作簿已重算。"_s);

    book.protectedDocument = true;
    editor->setWorkbook(book);
    QVERIFY(!insert->isEnabled() && !sum->isEnabled() && !finance->isEnabled() && !recent->isEnabled());
    QVERIFY(show->isEnabled() && trace->isEnabled() && check->isEnabled() && bookCalc->isEnabled());
}

void SpreadsheetTests::definedNamesRoundTrip()
{
    auto book = Workbook::blank();
    const auto main = book.sheets.first().name;
    const auto data = u"Sales '24"_s;
    book.sheets.append(Sheet(data));
    enter(book, 0, u"A1", u"2"_s);
    enter(book, 0, u"A2", u"3"_s);
    enter(book, 1, u"A1", u"10"_s);
    enter(book, 1, u"A2", u"20"_s);
    const auto mainRange = absoluteFormulaRange(main, Range::parse(u"A1:A2"));
    const auto localRange = absoluteFormulaRange(data, Range::parse(u"A1:A2"));
    QVERIFY(book.setDefinedName(-1, {u"Sales"_s, mainRange, {}, u"Annual sales"_s}));
    QVERIFY(book.setDefinedName(-1, {u"sales"_s, localRange, data}));
    QVERIFY(book.setDefinedName(-1, {u"TaxRate"_s, u"0.06"_s, {}, {}, true}));
    QVERIFY(book.setDefinedName(-1, {u"SalesAlias"_s, u"Sales"_s, data}));
    QVERIFY(book.setDefinedName(-1, {u"WholeSales"_s, u"'Sales ''24'!$A:$A"_s}));
    QVERIFY(!book.setDefinedName(-1, {u"SaLES"_s, localRange, data}));
    QVERIFY(!book.setDefinedName(-1, {u"A1"_s, localRange, data}));
    QVERIFY(!book.setDefinedName(-1, {u"R1C1"_s, localRange, data}));

    enter(book, 0, u"B1", u"=SUM(Sales)"_s);
    enter(book, 0, u"B2", u"=INDEX('Sales ''24'!sales,2)"_s);
    enter(book, 0, u"B3", u"=TaxRate*100"_s);
    enter(book, 0, u"B4", u"=Sales&\"Sales\""_s);
    enter(book, 1, u"B1", u"=SUM(SalesAlias)"_s);
    enter(book, 1, u"B2", u"=SUM(Sales)"_s);
    enter(book, 0, u"B5", u"=SUM(WholeSales)"_s);
    const auto values = calculate(book);
    QCOMPARE(result(book, values, 0, u"B1"), Value::numeric(5));
    QCOMPARE(result(book, values, 0, u"B2"), Value::numeric(20));
    QCOMPARE(result(book, values, 0, u"B3"), Value::numeric(6));
    QCOMPARE(result(book, values, 0, u"B5"), Value::numeric(30));
    QCOMPARE(result(book, values, 1, u"B1"), Value::numeric(30));
    QCOMPARE(resolvedFormulaReferences(book, 0, u"INDEX('Sales ''24'!sales,2)"_s),
             (QList<SheetReference>{{1, Range::parse(u"A1:A2")}}));
    QCOMPARE(resolvedFormulaRange(book, 1, u"SalesAlias"_s),
             (std::optional<SheetReference>{{1, Range::parse(u"A1:A2")}}));

    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto path = folder.filePath(u"names.xlsx"_s);
    QString error;
    QVERIFY2(writeXlsx(path, book, values, error), qPrintable(error));
    Workbook loaded;
    QVERIFY2(readXlsx(path, loaded, error), qPrintable(error));
    QVERIFY(loaded.compatibility.isEmpty());
    QCOMPARE(loaded.definedNames, book.definedNames);
    QCOMPARE(calculate(loaded), values);

    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    parts[u"xl/workbook.xml"_s].replace("<definedName name=\"Sales\"",
        "<definedName function=\"false\" vbProcedure=\"false\" name=\"Sales\"");
    const auto alternate = folder.filePath(u"explicit-false.xlsx"_s);
    QVERIFY2(writeZip(alternate, parts, error), qPrintable(error));
    Workbook compatible;
    QVERIFY2(readXlsx(alternate, compatible, error), qPrintable(error));
    QCOMPARE(compatible.definedNames, book.definedNames);
    QVERIFY(compatible.compatibility.isEmpty());

    auto withoutLocal = loaded;
    QVERIFY(withoutLocal.removeDefinedName(1));
    const auto afterDeletion = calculate(withoutLocal);
    QCOMPARE(result(withoutLocal, afterDeletion, 0, u"B1"), Value::numeric(5));
    QCOMPARE(result(withoutLocal, afterDeletion, 1, u"B2"), Value::error(u"#NAME?"_s));

    auto rewritten = loaded;
    QVERIFY(rewritten.setDefinedName(0, {u"Revenue"_s, mainRange}));
    QCOMPARE(rewritten.sheets.at(0).cell({0, 1}).formula, u"SUM(Revenue)"_s);
    QCOMPARE(rewritten.sheets.at(0).cell({3, 1}).formula, u"Revenue&\"Sales\""_s);
    QCOMPARE(rewritten.sheets.at(1).cell({1, 1}).formula, u"SUM(Sales)"_s);
    QVERIFY(rewritten.renameSheet(1, u"Regional"_s));
    QCOMPARE(rewritten.sheets.at(0).cell({1, 1}).formula, u"INDEX('Regional'!sales,2)"_s);
    QCOMPARE(rewritten.definedNames.at(1).scope, u"Regional"_s);
    QCOMPARE(rewritten.definedNames.at(4).formula, u"'Regional'!$A:$A"_s);
    QCOMPARE(rewritten.shiftSheet(1, Sheet::Axis::Row, 0, 1), Sheet::ShiftResult::Changed);
    QCOMPARE(rewritten.definedNames.at(1).formula, u"'Regional'!$A$2:$A$3"_s);
    QCOMPARE(rewritten.shiftSheet(1, Sheet::Axis::Column, 0, 1), Sheet::ShiftResult::Changed);
    QCOMPARE(rewritten.definedNames.at(4).formula, u"'Regional'!$B:$B"_s);
    QVERIFY(rewritten.moveSheet(1, 0));
    QVERIFY2(writeXlsx(path, rewritten, calculate(rewritten), error), qPrintable(error));
    Workbook reordered;
    QVERIFY2(readXlsx(path, reordered, error), qPrintable(error));
    QCOMPARE(reordered.definedNames, rewritten.definedNames);
    QCOMPARE(result(reordered, calculate(reordered), 1, u"B2"), Value::numeric(20));
    QVERIFY(reordered.removeDefinedName(1));
    QCOMPARE(result(reordered, calculate(reordered), 1, u"B2"), Value::error(u"#NAME?"_s));
    QVERIFY(reordered.setDefinedName(-1, {u"CycleOne"_s, u"CycleTwo"_s}));
    QVERIFY(reordered.setDefinedName(-1, {u"CycleTwo"_s, u"CycleOne"_s}));
    enter(reordered, 0, u"C1", u"=CycleOne"_s);
    QCOMPARE(result(reordered, calculate(reordered), 0, u"C1"), Value::error(u"#CIRC!"_s));
    QVERIFY(reordered.deleteSheet(0));
    QCOMPARE(result(reordered, calculate(reordered), 0, u"B2"), Value::error(u"#REF!"_s));

    MainWindow window;
    window.resize(1700, 720);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    QVERIFY(editor && view);
    editor->setWorkbook(loaded);
    editor->goTo(u"A1:A2"_s);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *name = dialog->findChild<QLineEdit *>(u"definedNameInput"_s);
        auto *scope = dialog->findChild<QComboBox *>(u"definedNameScope"_s);
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        if (name && scope && buttons) {
            name->setText(u"Quarter"_s);
            scope->setCurrentIndex(1);
            buttons->button(QDialogButtonBox::Ok)->click();
        }
        if (dialog->result() != QDialog::Accepted)
            dialog->reject();
    });
    editor->defineName();
    QVERIFY(editor->workbook().definedNameIndex(u"Quarter", main) >= 0);
    editor->history()->undo();
    QVERIFY(editor->workbook().definedNameIndex(u"Quarter", main) < 0);
    editor->history()->redo();
    editor->goTo(u"Quarter"_s);
    QCOMPARE(view->selectedRange(), Range::parse(u"A1:A2"));
    bool managerShown = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            auto *grid = dialog->findChild<QTableWidget *>(u"definedNamesTable"_s);
            managerShown = grid && grid->rowCount() == 5;
            dialog->reject();
        }
    });
    editor->manageNames();
    QVERIFY(managerShown);

    enter(loaded, 1, u"C4", u"=MissingName"_s);
    editor->setWorkbook(std::move(loaded));
    const auto jump = [&](auto command, QStringView expected) {
        bool found = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *list = dialog->findChild<QListWidget *>(u"formulaLocations"_s);
            if (list && list->count() == 1 && list->item(0)->text().startsWith(expected)) {
                found = true;
                dialog->accept();
            } else {
                dialog->reject();
            }
        });
        command();
        return found;
    };
    editor->goTo(u"B2"_s);
    QVERIFY(jump([&] { editor->traceFormula(false); }, data + u"!A1:A2"));
    QCOMPARE(editor->workbook().active, 1);
    QCOMPARE(view->selectedRange(), Range::parse(u"A1:A2"));
    // Both the directly named rectangle and the whole-column name produce cross-sheet dependents.
    bool dependentsFound = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            const auto *list = dialog->findChild<QListWidget *>(u"formulaLocations"_s);
            dependentsFound = list && list->count() == 2 && list->item(0)->text() == main + u"!B2"
                && list->item(1)->text() == main + u"!B5";
            dialog->accept();
        }
    });
    editor->traceFormula(true);
    QVERIFY(dependentsFound);
    QCOMPARE(editor->workbook().active, 0);
    QVERIFY(jump([&] { editor->checkFormulaErrors(); }, data + u"!C4　#NAME?"));
    QCOMPARE(editor->workbook().active, 1);
    QCOMPARE(view->currentAddress().name(), u"C4"_s);

    auto cached = editor->workbook();
    cached.sheets[1].setCell({3, 2}, {});
    auto cachedCell = cached.sheets.at(0).cell({7, 2});
    cachedCell.formula = u"UNSUPPORTED(A1)"_s;
    cachedCell.savedResult = Value::numeric(42);
    cached.sheets[0].setCell({7, 2}, cachedCell);
    editor->setWorkbook(std::move(cached));
    QVERIFY(jump([&] { editor->checkFormulaErrors(); }, main + u"!C8　使用文件缓存"));
    QCOMPARE(view->currentAddress().name(), u"C8"_s);
}

void SpreadsheetTests::homeRibbonMenus()
{
    MainWindow window;
    window.resize(1450, 730);
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *number = window.findChild<QComboBox *>(u"numberFormatMenu"_s);
    QVERIFY(editor && view && number);
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"0.25"_s);
    enter(book, 0, u"B1", u"0.12"_s);
    auto imported = book.sheets.first().cell({0, 1});
    imported.style = book.registerStyle({.numberFormat = u"0%"_s});
    book.sheets[0].setCell({0, 1}, imported);
    editor->setWorkbook(book);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const auto button = [&](QStringView name) -> QToolButton * {
        for (auto *item : window.findChildren<QToolButton *>()) {
            if (item->accessibleName() == name)
                return item;
        }
        return nullptr;
    };
    const auto action = [](QMenu *menu, QStringView name) -> QAction * {
        for (auto *item : menu->actions()) {
            if (item->text() == name)
                return item;
        }
        return nullptr;
    };
    const auto open = [](QToolButton *tool) {
        auto *menu = tool->menu();
        menu->popup(tool->mapToGlobal(QPoint(0, tool->height())));
        QApplication::processEvents();
        return menu;
    };
    const auto tile = [](QMenu *menu, QColor color) -> QToolButton * {
        for (auto *item : menu->findChildren<QToolButton *>()) {
            if (item->property("swatchColor").value<QColor>() == color)
                return item;
        }
        return nullptr;
    };

    editor->goTo(u"A1"_s);
    QCOMPARE(number->currentText(), u"常规"_s);
    const auto percent = number->findData(u"0.00%"_s);
    QVERIFY(percent >= 0);
    number->showPopup();
    QTRY_VERIFY(number->view()->isVisible());
    QCOMPARE(number->view()->font().pixelSize(), 15);
    QCOMPARE(number->itemData(percent, ChoiceMenus::SampleRole).toString(), u"25.00%"_s);
    const auto target = number->model()->index(percent, 0);
    number->view()->scrollTo(target);
    QTest::mouseClick(number->view()->viewport(), Qt::LeftButton, Qt::NoModifier,
                      number->view()->visualRect(target).center());
    QCOMPARE(editor->currentStyle().numberFormat, u"0.00%"_s);
    QCOMPARE(view->model()->index(0, 0).data().toString(), u"25.00%"_s);
    editor->goTo(u"B1"_s);
    QCOMPARE(number->currentIndex(), percent);
    QCOMPARE(editor->currentStyle().numberFormat, u"0%"_s);

    auto *format = button(u"格式");
    QVERIFY(format && format->menu());
    QVERIFY(action(format->menu(), u"单元格大小") && !action(format->menu(), u"单元格大小")->isEnabled());
    auto *custom = action(format->menu(), u"设置单元格格式…");
    QVERIFY(custom);
    bool sawFormatDialog = false;
    QString preview;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *entry = dialog->findChild<QLineEdit *>();
        auto *sample = dialog->findChild<QLabel *>(u"numberFormatSample"_s);
        if (entry && sample) {
            sawFormatDialog = true;
            entry->setText(u"0.000%"_s);
            preview = sample->text();
        }
        dialog->accept();
    });
    custom->trigger();
    QVERIFY(sawFormatDialog);
    QCOMPARE(preview, u"12.000%"_s);
    QCOMPARE(editor->currentStyle().numberFormat, u"0.000%"_s);
    QCOMPARE(number->currentIndex(), percent);

    auto *fill = button(u"填充颜色");
    auto *font = button(u"字体颜色");
    QVERIFY(fill && fill->menu() && font && font->menu());
    QCOMPARE(fill->popupMode(), QToolButton::MenuButtonPopup);
    const QColor red(u"#ff0000"_s);
    auto *palette = open(fill);
    QVERIFY(palette->isVisible());
    auto *reset = action(palette, u"无填充");
    QVERIFY(reset && reset->isChecked());
    auto *redTile = tile(palette, red);
    QVERIFY(redTile && redTile->isVisible());
    QTest::mouseClick(redTile, Qt::LeftButton);
    QVERIFY(!palette->isVisible());
    QCOMPARE(editor->currentStyle().background, red);
    open(fill);
    QVERIFY(redTile->isChecked() && !reset->isChecked());
    QTest::keyClick(palette, Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(), redTile);
    QTest::keyClick(redTile, Qt::Key_Right);
    auto *neighbor = qobject_cast<QToolButton *>(QApplication::focusWidget());
    QVERIFY(neighbor && neighbor != redTile);
    QTest::keyClick(neighbor, Qt::Key_Escape);
    QVERIFY(!palette->isVisible());
    QCOMPARE(editor->currentStyle().background, red);

    editor->goTo(u"C1"_s);
    QTest::mouseClick(fill, Qt::LeftButton, Qt::NoModifier, QPoint(8, fill->height() / 2));
    QCOMPARE(editor->currentStyle().background, red);
    reset->trigger();
    QVERIFY(!editor->currentStyle().background.isValid());

    auto *fontPalette = open(font);
    auto *more = action(fontPalette, u"更多颜色…");
    QVERIFY(more);
    const QColor customColor(u"#517293"_s);
    bool sawColorDialog = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QColorDialog *>(QApplication::activeModalWidget())) {
            sawColorDialog = true;
            dialog->setCurrentColor(customColor);
            dialog->accept();
        }
    });
    more->trigger();
    QVERIFY(sawColorDialog);
    QCOMPARE(editor->currentStyle().foreground, customColor);
    open(font);
    auto *recent = tile(fontPalette, customColor);
    QVERIFY(recent && recent->isVisible() && recent->isChecked());
    fontPalette->close();

    auto *rotation = button(u"文字方向");
    QVERIFY(rotation && rotation->menu());
    auto *vertical = action(rotation->menu(), u"竖排文字");
    QVERIFY(vertical);
    vertical->trigger();
    open(rotation);
    QVERIFY(vertical->isChecked());
    rotation->menu()->close();
}

void SpreadsheetTests::borderRibbonMenu()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *menu = window.findChild<QMenu *>(u"sheetBorderMenu"_s);
    QVERIFY(editor && view && menu);
    auto *button = qobject_cast<QToolButton *>(menu->parentWidget());
    QVERIFY(button && button->popupMode() == QToolButton::MenuButtonPopup);

    const auto actions = menu->actions();
    QCOMPARE(actions.size(), 24);
    for (int index = 0; index < actions.size(); ++index) {
        const bool separator = index == 4 || index == 10 || index == 16 || index == 22;
        QCOMPARE(actions.at(index)->isSeparator(), separator);
        if (!separator)
            QVERIFY(!actions.at(index)->icon().pixmap(QSize(24, 24)).isNull());
    }
    button->setFocus();
    QTest::keyClick(button, Qt::Key_Down, Qt::AltModifier);
    QVERIFY(menu->isVisible() && button->property("ribbonPopupOpen").toBool());
    QCOMPARE(menu->font().pixelSize(), 15);
    QCOMPARE(menu->activeAction(), actions.first());
    const auto highlight = menu->grab();
    const auto activeRow = menu->actionGeometry(menu->activeAction());
    const auto sample = QPoint(activeRow.right() - 10, activeRow.center().y());
    QCOMPARE(highlight.toImage().pixelColor(sample * highlight.devicePixelRatio()), QColor(u"#e7f1fb"_s));
    QTest::keyClick(menu, Qt::Key_Down);
    QCOMPARE(menu->activeAction(), actions.at(1));
    QTest::keyClick(menu, Qt::Key_Escape);
    QVERIFY(!menu->isVisible() && !button->property("ribbonPopupOpen").toBool());

    bool openedByArrow = false;
    const auto arrowCheck = connect(menu, &QMenu::aboutToShow, this, [&] {
        openedByArrow = button->property("ribbonPopupOpen").toBool();
        QTimer::singleShot(0, menu, &QMenu::close);
    });
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, QPoint(button->width() - 6, button->height() / 2));
    disconnect(arrowCheck);
    QVERIFY(openedByArrow);
    QTRY_VERIFY(!menu->isVisible() && !button->property("ribbonPopupOpen").toBool());

    const auto find = [](QMenu *popup, QStringView label) -> QAction * {
        for (auto *action : popup->actions()) {
            if (action->text() == label)
                return action;
        }
        return nullptr;
    };
    const auto open = [&](QMenu *popup) {
        popup->popup(button->mapToGlobal(QPoint(0, button->height())));
        QApplication::processEvents();
    };

    editor->goTo(u"B2"_s);
    auto *combined = find(menu, u"上框线和双下框线");
    QVERIFY(combined);
    const auto oldIcon = button->icon().cacheKey();
    combined->trigger();
    QCOMPARE(editor->currentStyle().top.line, u"thin"_s);
    QCOMPARE(editor->currentStyle().bottom.line, u"double"_s);
    QVERIFY(editor->currentStyle().left.line.isEmpty());
    QVERIFY(button->icon().cacheKey() != oldIcon);
    editor->goTo(u"C3"_s);
    button->click();
    QCOMPARE(editor->currentStyle().bottom.line, u"double"_s);

    auto *grid = find(menu, u"绘制边框网格");
    auto *type = find(menu, u"线型");
    auto *color = find(menu, u"线条颜色");
    QVERIFY(grid && type && type->menu() && color && color->menu());
    grid->trigger();
    QCOMPARE(editor->borderTool(), SpreadsheetEditor::BorderTool::Grid);
    open(menu);
    QVERIFY(menu->isVisible() && grid->isChecked());
    menu->close();

    auto *dashed = find(type->menu(), u"虚线");
    QVERIFY(dashed && dashed->isCheckable());
    const auto formerSample = type->icon().cacheKey();
    dashed->trigger();
    QVERIFY(type->icon().cacheKey() != formerSample);
    open(menu);
    menu->setActiveAction(type);
    QTest::keyClick(menu, Qt::Key_Right);
    QTRY_VERIFY(type->menu()->isVisible());
    QVERIFY(dashed->isChecked() && button->property("ribbonPopupOpen").toBool());
    QTest::keyClick(type->menu(), Qt::Key_Left);
    QVERIFY(menu->isVisible() && !type->menu()->isVisible());
    menu->close();

    const QColor red(Qt::red);
    open(menu);
    open(color->menu());
    QToolButton *redTile = nullptr;
    for (auto *tile : color->menu()->findChildren<QToolButton *>()) {
        if (tile->property("swatchColor").value<QColor>() == red)
            redTile = tile;
    }
    QVERIFY(redTile && redTile->isVisible());
    const auto formerSwatch = color->icon().cacheKey();
    QTest::mouseClick(redTile, Qt::LeftButton);
    QVERIFY(!color->menu()->isVisible() && !menu->isVisible());
    QVERIFY(color->icon().cacheKey() != formerSwatch);

    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->visualRect(view->model()->index(3, 3)).center());
    QCOMPARE(editor->currentStyle().top, (Border{u"dashed"_s, red}));
    grid->trigger();
    QCOMPARE(editor->borderTool(), SpreadsheetEditor::BorderTool::None);
    open(menu);
    QVERIFY(!grid->isChecked());
    menu->close();
}

void SpreadsheetTests::spreadsheetContextMenus()
{
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"=6*7"_s);
    book.sheets[0].hiddenRows.insert(1);
    book.sheets[0].hiddenColumns.insert(2);
    book.addSheet(u"第二页"_s);
    const auto hidden = book.addSheet(u"隐藏来源"_s);
    QVERIFY(book.setSheetVisibility(hidden, Sheet::Hidden));
    book.setActiveSheet(0);

    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *view = window.findChild<SheetView *>();
    auto *tabs = window.findChild<QTabBar *>(u"sheetTabs"_s);
    QVERIFY(editor && view && tabs);
    editor->setWorkbook(book);
    QApplication::clipboard()->clear();

    QString name;
    QHash<QString, bool> enabled;
    bool hasCopyIcon = false;
    bool hasCopyHint = false;
    const auto read = [&](QString action = {}) {
        name.clear();
        enabled.clear();
        hasCopyIcon = false;
        hasCopyHint = false;
        QTimer::singleShot(0, &window, [&, action] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu || !menu->objectName().endsWith(u"ContextMenu")) {
                menu = nullptr;
                for (auto *candidate : editor->findChildren<QMenu *>(QString{}, Qt::FindDirectChildrenOnly)) {
                    if (candidate->objectName().endsWith(u"ContextMenu")) {
                        menu = candidate;
                        break;
                    }
                }
            }
            if (!menu)
                return;
            name = menu->objectName();
            QAction *activate = nullptr;
            const auto collect = [&](QMenu *popup, const QString &prefix, const auto &collect) -> void {
                for (auto *item : popup->actions()) {
                    if (item->isSeparator())
                        continue;
                    const auto label = item->text().section(u'\t', 0, 0);
                    const auto path = prefix + label;
                    enabled.insert(path, item->isEnabled());
                    if (label == u"复制") {
                        hasCopyIcon = !item->icon().isNull();
                        hasCopyHint = item->text().contains(u'\t') && item->shortcut().isEmpty();
                    }
                    if (path == action && item->isEnabled())
                        activate = item;
                    if (auto *child = item->menu())
                        collect(child, path + u"/"_s, collect);
                }
            };
            collect(menu, {}, collect);
            menu->close();
            if (activate)
                activate->trigger();
        });
    };
    const auto rightMenu = [&](QWidget *target, QPoint point, QString action = {}) {
        read(action);
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, target->mapToGlobal(point));
        QApplication::sendEvent(target, &event);
        QApplication::processEvents();
    };
    const auto cell = [&](int row, int column) { return view->visualRect(view->model()->index(row, column)).center(); };

    editor->goTo(u"B3:D4"_s);
    auto *port = view->viewport();
    const auto inside = cell(3, 3);
    QMouseEvent press(QEvent::MouseButtonPress, inside, port->mapToGlobal(inside),
                      Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(port, &press);
    rightMenu(port, inside);
    QCOMPARE(name, u"cellContextMenu"_s);
    QCOMPARE(view->currentAddress(), Address::parse(u"B3"));
    QCOMPARE(view->selectedRange(), Range::parse(u"B3:D4"));
    QVERIFY(enabled.value(u"合并单元格"_s) && !enabled.value(u"粘贴"_s));
    QVERIFY(hasCopyIcon && hasCopyHint);

    QApplication::clipboard()->setText(u"文本"_s);
    rightMenu(port, cell(4, 4));
    QCOMPARE(view->currentAddress(), Address::parse(u"E5"));
    QCOMPARE(view->selectedRange(), Range::parse(u"E5"));
    QVERIFY(enabled.value(u"选择性粘贴/粘贴值"_s));
    QVERIFY(!enabled.value(u"选择性粘贴/粘贴公式"_s) && !enabled.value(u"合并单元格"_s));
    editor->goTo(u"A1"_s);
    editor->copy();
    rightMenu(port, cell(4, 4), u"选择性粘贴/粘贴值"_s);
    QVERIFY(enabled.value(u"选择性粘贴/粘贴公式"_s));
    const auto pasted = editor->workbook().sheets.first().cell({4, 4});
    QCOMPARE(pasted.value, Value::numeric(42));
    QVERIFY(pasted.formula.isEmpty());

    auto *rowHeader = view->verticalHeader()->viewport();
    rightMenu(rowHeader, {rowHeader->width() / 2, cell(2, 0).y()}, u"取消隐藏行"_s);
    QCOMPARE(name, u"rowContextMenu"_s);
    QVERIFY(enabled.value(u"行高…"_s) && enabled.value(u"取消隐藏行"_s));
    QVERIFY(!editor->workbook().sheets.first().hiddenRows.contains(1));
    QCOMPARE(view->selectedRange(), (Range{{2, 0}, {2, MaxColumns - 1}}));
    read();
    QTest::keyClick(view, Qt::Key_F10, Qt::ShiftModifier);
    QCOMPARE(name, u"rowContextMenu"_s);

    auto *columnHeader = view->horizontalHeader()->viewport();
    rightMenu(columnHeader, {cell(0, 3).x(), columnHeader->height() / 2}, u"取消隐藏列"_s);
    QCOMPARE(name, u"columnContextMenu"_s);
    QVERIFY(enabled.value(u"自动调整列宽"_s) && enabled.value(u"取消隐藏列"_s));
    QVERIFY(!editor->workbook().sheets.first().hiddenColumns.contains(2));

    editor->goTo(u"A1"_s);
    rightMenu(port, cell(0, 0), u"编辑单元格"_s);
    QVERIFY(enabled.value(u"编辑单元格"_s));
    QTRY_VERIFY(window.focusWidget() && window.focusWidget()->objectName() == u"cellEdit");
    auto *input = qobject_cast<QLineEdit *>(window.focusWidget());
    QVERIFY(input && input->isVisible());
    QTest::keyClick(input, Qt::Key_Escape);

    rightMenu(tabs, tabs->tabRect(1).center(), u"向左移动"_s);
    QCOMPARE(name, u"sheetTabContextMenu"_s);
    QVERIFY(enabled.value(u"向左移动"_s) && !enabled.value(u"向右移动"_s));
    QVERIFY(enabled.value(u"取消隐藏工作表…"_s));
    QCOMPARE(editor->workbook().sheets.first().name, u"第二页"_s);
    tabs->setFocus();
    read();
    QTest::keyClick(tabs, Qt::Key_F10, Qt::ShiftModifier);
    QCOMPARE(name, u"sheetTabContextMenu"_s);
    QVERIFY(!enabled.value(u"向左移动"_s) && enabled.value(u"向右移动"_s));

    book.protectedDocument = true;
    editor->setWorkbook(book);
    rightMenu(port, cell(0, 0));
    QVERIFY(enabled.value(u"复制"_s));
    QVERIFY(!enabled.value(u"剪切"_s) && !enabled.value(u"编辑单元格"_s) && !enabled.value(u"删除"_s));
}

void SpreadsheetTests::quickFileToolsAndRecentWorkbooks()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto oldFormat = QSettings::defaultFormat();
    const auto oldOrganization = QCoreApplication::organizationName();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.path());
    QCoreApplication::setOrganizationName(u"OwlOfficeSpreadsheetTests"_s);
    const auto restore = qScopeGuard([&] {
        QSettings::setDefaultFormat(oldFormat);
        QCoreApplication::setOrganizationName(oldOrganization);
    });
    QVERIFY(QDir(folder.path()).mkdir(u"another"_s));
    const auto first = folder.filePath(u"预算 & 采购.csv"_s);
    const auto second = folder.filePath(u"another/预算 & 采购.csv"_s);
    const auto writeCsvFile = [](const QString &path, const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    QVERIFY(writeCsvFile(first, "11\n"));
    QVERIFY(writeCsvFile(second, "22\n"));

    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto *editor = window.findChild<SpreadsheetEditor *>();
        auto *top = window.findChild<QWidget *>(u"ribbonTop"_s);
        auto *mark = window.findChild<QWidget *>(u"workbookMark"_s);
        auto *recent = window.findChild<QToolButton *>(u"recentWorkbooksButton"_s);
        QVERIFY(editor && top && mark && recent && recent->menu());
        QVERIFY(!window.windowIcon().isNull());
        const auto rendered = mark->grab();
        const auto reference = window.windowIcon().pixmap(mark->size(), rendered.devicePixelRatio());
        const auto sample = QPoint(4, 13) * rendered.devicePixelRatio();
        QCOMPARE(rendered.toImage().pixelColor(sample), reference.toImage().pixelColor(sample));

        QList<QToolButton *> buttons;
        for (auto *tool : top->findChildren<QToolButton *>()) {
            if (tool->property("quickFile").toBool())
                buttons.append(tool);
        }
        QCOMPARE(buttons.size(), 6);
        for (auto *tool : buttons) {
            QCOMPARE(tool->toolButtonStyle(), Qt::ToolButtonIconOnly);
            QCOMPARE(tool->size(), recent->size());
            QVERIFY(!tool->icon().isNull() && !tool->accessibleName().isEmpty() && !tool->toolTip().isEmpty());
        }
        auto *menu = recent->menu();
        QTest::keyClick(recent, Qt::Key_Down);
        QVERIFY(menu->isVisible());
        QCOMPARE(menu->actions().size(), 1);
        QVERIFY(!menu->actions().first()->isEnabled());
        menu->close();

        QVERIFY(window.openPath(first));
        QVERIFY(window.openPath(second));
        QVERIFY(window.openPath(first));
        QTest::keyClick(recent, Qt::Key_Down);
        QVERIFY(menu->isVisible());
        QCOMPARE(menu->actions().size(), 2);
        QCOMPARE(menu->actions().first()->toolTip(), QFileInfo(first).canonicalFilePath());
        QCOMPARE(menu->actions().last()->toolTip(), QFileInfo(second).canonicalFilePath());
        QVERIFY(menu->actions().first()->text().contains(u"&&"));
        QVERIFY(menu->actions().first()->text() != menu->actions().last()->text());
        auto *reopen = menu->actions().last();
        menu->close();
        reopen->trigger();
        QCOMPARE(editor->currentValue(), Value::numeric(22));
    }

    const auto firstCanonical = QFileInfo(first).canonicalFilePath();
    QVERIFY(QFile::remove(first));
    MainWindow reopened;
    auto *fileMenu = reopened.findChild<QMenu *>(u"fileRecentWorkbooksMenu"_s);
    QVERIFY(fileMenu);
    fileMenu->popup(QPoint(10, 10));
    QApplication::processEvents();
    QCOMPARE(fileMenu->actions().size(), 2);
    QCOMPARE(fileMenu->actions().first()->toolTip(), QFileInfo(second).canonicalFilePath());
    QVERIFY(fileMenu->actions().first()->isEnabled());
    QCOMPARE(fileMenu->actions().last()->toolTip(), firstCanonical);
    QVERIFY(!fileMenu->actions().last()->isEnabled());
    fileMenu->close();
}

void SpreadsheetTests::saveOpenedWorkbook()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto original = folder.filePath(u"原工作簿.xlsx"_s);
    auto book = Workbook::blank();
    QVERIFY(book.renameSheet(0, u"报表, O'Brien"_s));
    enter(book, 0, u"A1", u"10"_s);
    QString error;
    QVERIFY2(writeXlsx(original, book, calculate(book), error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(original, parts, error), qPrintable(error));
    const auto workbookPart = u"xl/workbook.xml"_s;
    const auto worksheetPart = u"xl/worksheets/sheet1.xml"_s;
    const auto printerPart = u"xl/printerSettings/printerSettings1.bin"_s;
    const QByteArray printer("\x00\x01\xff\x02", 4);
    parts[u"xl/styles.xml"_s].replace("numFmtId=\"0\"", "numFmtId=\"58\"");
    parts[workbookPart].replace("<calcPr", "<definedNames>"
        "<definedName name=\"_xlnm.Print_Area\" localSheetId=\"0\">'报表, O''Brien'!$A$1:$D$9,'报表, O''Brien'!$F$1</definedName>"
        "<definedName name=\"_xlnm.Print_Titles\" localSheetId=\"0\">'报表, O''Brien'!$1:$2,'报表, O''Brien'!$A:$B</definedName>"
        "</definedNames><calcPr");
    parts[workbookPart].replace("</workbook>", "<extLst><ext uri=\"{140A7094-0E35-4892-8432-C4D2E57EDEB5}\">"
        "<x15:workbookPr xmlns:x15=\"http://schemas.microsoft.com/office/spreadsheetml/2010/11/main\" chartTrackingRefBase=\"1\"/>"
        "</ext></extLst></workbook>");
    parts[worksheetPart].replace("<dimension", "<sheetPr><pageSetUpPr fitToPage=\"1\"/></sheetPr><dimension");
    parts[worksheetPart].replace("</worksheet>", "<printOptions gridLines=\"1\"/>"
        "<pageMargins left=\"0.25\" right=\"0.25\" top=\"0.75\" bottom=\"0.75\" header=\"0.3\" footer=\"0.3\"/>"
        "<pageSetup xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" orientation=\"landscape\" "
        "paperSize=\"9\" fitToHeight=\"0\" r:id=\"rId1\"/></worksheet>");
    parts[u"xl/worksheets/_rels/sheet1.xml.rels"_s] = "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/printerSettings\" "
        "Target=\"../printerSettings/printerSettings1.bin\"/></Relationships>";
    parts[u"[Content_Types].xml"_s].replace("</Types>", "<Override PartName=\"/xl/printerSettings/printerSettings1.bin\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.printerSettings\"/></Types>");
    parts[printerPart] = printer;
    QVERIFY2(writeZip(original, parts, error), qPrintable(error));

    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.openPath(original));
    auto *editor = window.findChild<SpreadsheetEditor *>();
    auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
    QVERIFY(editor && formula);
    QVERIFY2(editor->workbook().compatibility.isEmpty(), qPrintable(editor->workbook().compatibility.values().join(u'、')));
    const auto quickButtons = window.findChild<QWidget *>(u"ribbonTop"_s)->findChildren<QToolButton *>();
    const auto saveButton = std::ranges::find_if(quickButtons, [](const QToolButton *button) {
        return button->accessibleName() == u"保存";
    });
    QVERIFY(saveButton != quickButtons.end());
    auto *save = *saveButton;
    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "25");
    QTest::keyClick(formula, Qt::Key_Return);
    const auto nativeDialogsDisabled = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([&] { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogsDisabled); });
    bool unexpectedDialog = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            unexpectedDialog = true;
            dialog->reject();
        }
    });
    save->click();
    QApplication::processEvents();
    QVERIFY(!unexpectedDialog);
    QVERIFY(editor->history()->isClean());

    Workbook reopened;
    QVERIFY2(readXlsx(original, reopened, error), qPrintable(error));
    QVERIFY(reopened.compatibility.isEmpty());
    const auto edited = reopened.sheets.first().cell({0, 0});
    QCOMPARE(edited.value, Value::numeric(25));
    QCOMPARE(reopened.style(edited.style).originalNumberFormatId, 58);
    QCOMPARE(reopened.chartTrackingRefBase, std::optional(true));
    const auto &print = reopened.sheets.first().print;
    QCOMPARE(print.pageProperties.value(u"fitToPage"_s), u"1"_s);
    QCOMPARE(print.options.value(u"gridLines"_s), u"1"_s);
    QCOMPARE(print.margins.value(u"left"_s), u"0.25"_s);
    QCOMPARE(print.setup.value(u"orientation"_s), u"landscape"_s);
    QCOMPARE(print.setup.value(u"paperSize"_s), u"9"_s);
    QCOMPARE(print.printerSettings, printer);
    QCOMPARE(print.areas, (QList<Range>{Range::parse(u"A1:D9"), Range::parse(u"F1")}));
    QCOMPARE(print.titles.size(), 2);
    QVERIFY(print.titles.first().rows && !print.titles.last().rows);
    QCOMPARE(reopened.shiftSheet(0, Sheet::Axis::Row, 0, 1), Sheet::ShiftResult::Changed);
    QCOMPARE(reopened.sheets.first().print.areas.first().name(), u"A2:D10"_s);
    QCOMPARE(reopened.sheets.first().print.titles.first().range.first.row, 1);
    QCOMPARE(reopened.sheets.first().print.titles.last().range.first.row, 0);

    parts[workbookPart].replace("</definedNames>", "<definedName name=\"_xlnm.UnsupportedName\">0.06</definedName></definedNames>");
    const auto withName = folder.filePath(u"需要兼容副本.xlsx"_s);
    QVERIFY2(writeZip(withName, parts, error), qPrintable(error));
    QVERIFY(window.openPath(withName));
    QVERIFY(!editor->workbook().compatibility.isEmpty());
    formula->setFocus();
    formula->selectAll();
    QTest::keyClicks(formula, "36");
    QTest::keyClick(formula, Qt::Key_Return);
    QTimer::singleShot(0, &window, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            unexpectedDialog = true;
            dialog->reject();
        }
    });
    save->click();
    QApplication::processEvents();
    QVERIFY(!unexpectedDialog);
    QVERIFY(editor->history()->isClean());
    ZipPackage preserved;
    QVERIFY2(readZip(withName, preserved, error), qPrintable(error));
    QCOMPARE(preserved[workbookPart], parts[workbookPart]);
    QCOMPARE(preserved[printerPart], parts[printerPart]);
    QVERIFY2(readXlsx(withName, reopened, error), qPrintable(error));
    QCOMPARE(reopened.sheets.first().cell({0, 0}).value, Value::numeric(36));

    editor->changeAxis(true, true);
    QVERIFY(!editor->history()->isClean());
    bool explained = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (auto *message = qobject_cast<QMessageBox *>(dialog))
            explained = message->text().contains(u"名称") && message->text().contains(u"另存副本");
        if (dialog)
            dialog->reject();
    });
    save->click();
    QVERIFY(explained);
    ZipPackage untouched;
    QVERIFY2(readZip(withName, untouched, error), qPrintable(error));
    QCOMPARE(untouched, preserved);

    editor->history()->undo();
    QVERIFY(editor->history()->isClean());
}

void SpreadsheetTests::draftStoreIsolation()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto storage = directory.filePath(u"recovery"_s);
    const DraftStore store(storage);
    QString error;
    auto first = store.create(error);
    auto second = store.create(error);
    auto untitled = store.create(error);
    QVERIFY2(first && second && untitled, qPrintable(error));
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"10"_s);
    enter(book, 0, u"B2", u"=A1*2"_s);
    book.sheets[0].print.areas.append(Range::parse(u"A1:D10"));
    book.compatibility.insert(u"Imported metadata"_s);
    WorkbookDraft a{book, calculate(book), directory.filePath(u"one/Report.xlsx"_s), {0, 0},
                    PendingCellInput{{2, 4}, u"=SUM(A1:B"_s, 7, true}};
    auto b = a;
    b.originalPath = directory.filePath(u"two/Report.xlsx"_s);
    b.input.reset();
    enter(b.book, 0, u"A1", u"9"_s);
    b.results = calculate(b.book);
    auto blank = b;
    blank.originalPath.clear();
    blank.input = PendingCellInput{{0, 0}, {}, 0, false};
    QVERIFY2(first->save(a, error), qPrintable(error));
    QVERIFY2(second->save(b, error), qPrintable(error));
    QVERIFY2(untitled->save(blank, error), qPrintable(error));
    QVERIFY(store.entries().isEmpty());
    first.reset();
    second.reset();
    untitled.reset();
    QCOMPARE(store.entries().size(), 3);
    const auto matching = store.entries(a.originalPath);
    QCOMPARE(matching.size(), 1);
    QVERIFY(matching.first().readable);
    auto claimed = store.claim(matching.first().id);
    QVERIFY(claimed);
    QVERIFY(!store.claim(matching.first().id));
    WorkbookDraft restored;
    QVERIFY2(claimed->load(restored, error), qPrintable(error));
    QCOMPARE(restored.input, a.input);
    QCOMPARE(restored.book.filePath, a.originalPath);
    QCOMPARE(restored.book.compatibility, a.book.compatibility);
    QCOMPARE(restored.book.sheets.first().print.areas, a.book.sheets.first().print.areas);
    QCOMPARE(result(restored.book, restored.results, 0, u"B2"), Value::numeric(20));

    auto invalid = a;
    invalid.book.protectedDocument = true;
    QVERIFY(!claimed->save(invalid, error));
    QVERIFY2(claimed->load(restored, error), qPrintable(error));
    QCOMPARE(restored.input, a.input);
    QVERIFY2(claimed->discard(error), qPrintable(error));
    // A snapshot prepared before discard cannot recreate the retired draft.
    QVERIFY2(claimed->save(a, error), qPrintable(error));
    claimed.reset();
    QVERIFY(store.entries(a.originalPath).isEmpty());
    QCOMPARE(store.entries(b.originalPath).size(), 1);
    auto remaining = store.claim(store.entries(b.originalPath).first().id);
    QVERIFY(remaining);
    QVERIFY2(remaining->load(restored, error), qPrintable(error));
    QCOMPARE(result(restored.book, restored.results, 0, u"B2"), Value::numeric(18));
    const auto others = store.entries();
    QCOMPARE(others.size(), 1);
    QVERIFY(others.first().originalPath.isEmpty());
    auto noPath = store.claim(others.first().id);
    QVERIFY(noPath);
    QVERIFY2(noPath->load(restored, error), qPrintable(error));
    QCOMPARE(restored.input, blank.input);
}

void SpreadsheetTests::draftRecoveryLifecycle()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QDir root(directory.path());
    QVERIFY(root.mkdir(u"one"_s) && root.mkdir(u"two"_s));
    const auto firstPath = directory.filePath(u"one/Report.xlsx"_s);
    const auto secondPath = directory.filePath(u"two/Report.xlsx"_s);
    const auto recoveryDirectory = directory.filePath(u"drafts"_s);
    auto first = Workbook::blank();
    auto second = Workbook::blank();
    enter(first, 0, u"A1", u"1"_s);
    enter(second, 0, u"A1", u"2"_s);
    QString error;
    QVERIFY2(writeXlsx(firstPath, first, calculate(first), error), qPrintable(error));
    QVERIFY2(writeXlsx(secondPath, second, calculate(second), error), qPrintable(error));
    const auto bytes = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const auto firstBytes = bytes(firstPath);
    const auto secondBytes = bytes(secondPath);
    QVERIFY(!firstBytes.isEmpty() && !secondBytes.isEmpty());
    const auto storedCount = [&] {
        return QDir(recoveryDirectory).entryList({u"*.draft"_s}, QDir::Files).size();
    };
    {
        MainWindow window(nullptr, recoveryDirectory);
        window.show();
        QVERIFY(window.openPath(firstPath));
        auto *editor = window.findChild<SpreadsheetEditor *>();
        auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
        QVERIFY(editor && formula);
        editor->goTo(u"A1"_s);
        formula->setFocus();
        formula->selectAll();
        QTest::keyClicks(formula, "11");
        QTest::keyClick(formula, Qt::Key_Return);
        QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value, Value::numeric(11));
        editor->goTo(u"C3"_s);
        formula->setFocus();
        QTest::keyClicks(formula, "=SUM(A1:");
        QVERIFY(formula->isModified());
        QTRY_COMPARE_WITH_TIMEOUT(storedCount(), 1, 6000);
        QCOMPARE(bytes(firstPath), firstBytes);
        // Destroy the window without closeEvent to simulate an interrupted session.
    }
    {
        MainWindow window(nullptr, recoveryDirectory);
        window.show();
        QVERIFY(window.openPath(secondPath));
        auto *editor = window.findChild<SpreadsheetEditor *>();
        auto *grid = window.findChild<SheetView *>();
        QVERIFY(editor && grid);
        QCOMPARE(editor->currentValue(), Value::numeric(2));
        editor->goTo(u"B2"_s);
        grid->editCurrentCell();
        auto *input = window.findChild<QLineEdit *>(u"cellEdit"_s);
        QVERIFY(input);
        QTest::keyClicks(input, "unfinished");
        QTRY_COMPARE_WITH_TIMEOUT(storedCount(), 2, 6000);
        QCOMPARE(bytes(secondPath), secondBytes);
    }

    const auto draftButton = [](QStringView id) -> QPushButton * {
        auto *dialog = QApplication::activeModalWidget();
        return dialog ? dialog->findChild<QPushButton *>(id.toString()) : nullptr;
    };
    const auto chooseButton = [&](MainWindow &window, const QString &id) {
        QTimer::singleShot(0, &window, [&, id] {
            if (auto *button = draftButton(id))
                button->click();
            else if (auto *box = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                box->reject();
        });
    };
    const DraftStore store(recoveryDirectory);
    QCOMPARE(store.entries().size(), 2);
    {
        MainWindow window(nullptr, recoveryDirectory);
        window.show();
        chooseButton(window, u"restoreDraftButton"_s);
        QVERIFY(window.openPath(firstPath));
        auto *editor = window.findChild<SpreadsheetEditor *>();
        auto *formula = window.findChild<QLineEdit *>(u"formulaInput"_s);
        QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value, Value::numeric(11));
        QCOMPARE(editor->draftSelection(), (Address{2, 2}));
        QCOMPARE(formula->text(), u"=SUM(A1:"_s);
        QVERIFY(formula->isModified());
        QVERIFY(editor->hasUnsavedChanges());
        QCOMPARE(store.entries().size(), 1);
        const auto native = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
        const auto reset = qScopeGuard([&] { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native); });
        QAction *save = nullptr;
        for (auto *action : window.findChildren<QAction *>()) {
            if (action->shortcut() == QKeySequence::Save) {
                save = action;
                break;
            }
        }
        QVERIFY(save);
        bool originalBlocked = false;
        const auto chooseFile = [&](const QString &path, bool existing) {
            QTimer::singleShot(0, &window, [&, path, existing] {
                auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                if (!dialog)
                    return;
                dialog->setOption(QFileDialog::DontConfirmOverwrite);
                dialog->selectFile(path);
                if (existing) {
                    QTimer::singleShot(0, &window, [&] {
                        if (auto *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                            originalBlocked = warning->text().contains(u"恢复的草稿");
                            warning->accept();
                        }
                    });
                }
                QMetaObject::invokeMethod(dialog, "accept");
            });
        };
        formula->selectAll();
        QTest::keyClicks(formula, "=A1*2");
        chooseFile(firstPath, true);
        save->trigger();
        QVERIFY(originalBlocked);
        QCOMPARE(bytes(firstPath), firstBytes);
        const auto copy = directory.filePath(u"Recovered.xlsx"_s);
        chooseFile(copy, false);
        save->trigger();
        QVERIFY(QFileInfo::exists(copy));
        Workbook reopened;
        QVERIFY2(readXlsx(copy, reopened, error), qPrintable(error));
        QCOMPARE(result(reopened, calculate(reopened), 0, u"C3"), Value::numeric(22));
        QCOMPARE(bytes(firstPath), firstBytes);
        QCOMPARE(storedCount(), 1);
    }
    {
        MainWindow window(nullptr, recoveryDirectory);
        window.show();
        chooseButton(window, u"deferDraftButton"_s);
        QVERIFY(window.openPath(secondPath));
        QCOMPARE(window.findChild<SpreadsheetEditor *>()->currentValue(), Value::numeric(2));
        QCOMPARE(storedCount(), 1);
    }
    {
        MainWindow window(nullptr, recoveryDirectory);
        window.show();
        chooseButton(window, u"restoreDraftButton"_s);
        QVERIFY(window.openPath(secondPath));
        const auto *editor = window.findChild<SpreadsheetEditor *>();
        QCOMPARE(editor->pendingCellInput(), (std::optional(PendingCellInput{{1, 1}, u"unfinished"_s, 10, true})));
        QCOMPARE(editor->workbook().sheets.first().cell({1, 1}).value, Value{});
    }
    {
        MainWindow window(nullptr, recoveryDirectory);
        window.show();
        chooseButton(window, u"discardDraftButton"_s);
        QVERIFY(window.openPath(secondPath));
        const auto *editor = window.findChild<SpreadsheetEditor *>();
        QCOMPARE(editor->currentValue(), Value::numeric(2));
        QVERIFY(!editor->hasUnsavedChanges());
        QCOMPARE(storedCount(), 0);
        QCOMPARE(bytes(secondPath), secondBytes);
    }
}

void SpreadsheetTests::preserveXlsxCellValues()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto path = folder.filePath(u"图表和验证.xlsx"_s);
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"10"_s);
    enter(book, 0, u"A2", u"20"_s);
    enter(book, 0, u"B1", u"=A1+A2"_s);
    enter(book, 0, u"C1", u"hello"_s);
    enter(book, 0, u"D1", u"hello"_s);
    enter(book, 0, u"Y1", u"=A1+Z1"_s);
    enter(book, 0, u"Z1", u"=XLOOKUP(A1,A1:A2,A1:A2)"_s);
    const auto unsupported = Address::parse(u"Z1");
    auto cached = book.sheets[0].cell(unsupported);
    cached.savedResult = Value::numeric(6);
    book.sheets[0].setCell(unsupported, cached);
    SheetChart chart;
    chart.source = Range::parse(u"A1:B2");
    chart.anchor = {4, 0};
    chart.title = u"销售图表"_s;
    book.sheets[0].charts.append(chart);
    const int other = book.addSheet(u"原样保留"_s);
    enter(book, other, u"A1", u"保留"_s);

    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    const auto sheetPath = u"xl/worksheets/sheet1.xml"_s;
    const auto bookPath = u"xl/workbook.xml"_s;
    const auto stringsPath = u"xl/sharedStrings.xml"_s;
    parts[bookPath].replace("fullCalcOnLoad=\"1\"", "fullCalcOnLoad=\"0\"");
    auto &sheet = parts[sheetPath];
    sheet.replace("<c r=\"C1\" t=\"inlineStr\"><is><t xml:space=\"preserve\">hello</t></is></c>",
                  "<c r=\"C1\" t=\"s\"><v>0</v></c>");
    sheet.replace("<c r=\"D1\" t=\"inlineStr\"><is><t xml:space=\"preserve\">hello</t></is></c>",
                  "<c r=\"D1\" t=\"s\"><v>0</v></c>");
    QVERIFY(sheet.contains("r=\"C1\" t=\"s\"") && sheet.contains("r=\"D1\" t=\"s\""));
    sheet.replace("<drawing", "<dataValidations count=\"1\"><dataValidation type=\"whole\" sqref=\"A1\"><formula1>1</formula1>"
                              "<formula2>100</formula2></dataValidation></dataValidations><hyperlinks><hyperlink ref=\"A2\" location=\"A1\"/></hyperlinks><drawing");
    parts[u"xl/_rels/workbook.xml.rels"_s].replace("</Relationships>",
        "<Relationship Id=\"strings\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings\" "
        "Target=\"sharedStrings.xml\"/></Relationships>");
    parts[u"[Content_Types].xml"_s].replace("</Types>", "<Override PartName=\"/xl/sharedStrings.xml\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml\"/></Types>");
    parts[stringsPath] = "<sst xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" count=\"2\" uniqueCount=\"1\">"
                         "<si><t>hello</t></si></sst>";
    QVERIFY2(writeZip(path, parts, error), qPrintable(error));

    XlsxSource source;
    QVERIFY2(readXlsx(path, book, error, nullptr, &source), qPrintable(error));
    QVERIFY(book.compatibility.contains(uiText(u"单元格超链接")));
    QCOMPARE(book.sheets.first().validations.size(), 1);
    enter(book, 0, u"A1", u"23"_s);
    const auto replacement = u" 中文 & <含符号> _x0001_ "_s;
    enter(book, 0, u"C1", replacement);
    QCOMPARE(saveXlsxValues(path, book, source, error), XlsxValueSave::Saved);
    ZipPackage updated;
    QVERIFY2(readZip(path, updated, error), qPrintable(error));
    QCOMPARE(updated.keys(), parts.keys());
    for (auto part = parts.cbegin(); part != parts.cend(); ++part) {
        if (part.key() != sheetPath && part.key() != bookPath && part.key() != stringsPath)
            QCOMPARE(updated.value(part.key()), part.value());
    }
    QVERIFY(updated.value(bookPath).contains("fullCalcOnLoad=\"1\""));
    QVERIFY(updated.value(sheetPath).contains("<dataValidation"));
    QVERIFY(!updated.value(stringsPath).contains("count="));
    QVERIFY(!updated.value(stringsPath).contains("uniqueCount="));
    QVERIFY(updated.value(stringsPath).contains("<si><t>hello</t></si>"));

    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QCOMPARE(reopened.sheets.first().cell({0, 1}).savedResult, Value::numeric(43));
    QCOMPARE(result(reopened, calculate(reopened), 0, u"B1"), Value::numeric(43));
    QCOMPARE(reopened.sheets.first().cell({0, 2}).value, Value::string(replacement));
    QCOMPARE(reopened.sheets.first().cell({0, 3}).value, Value::string(u"hello"_s));
    QCOMPARE(reopened.sheets.first().charts.size(), 1);
    QCOMPARE(reopened.sheets.first().cell(Address::parse(u"Y1")).savedResult, Value::numeric(16));
    QCOMPARE(reopened.sheets.first().cell(unsupported).savedResult, Value::numeric(6));

    auto attempted = book;
    enter(attempted, 0, u"A1", u"=1+1"_s);
    QCOMPARE(saveXlsxValues(path, attempted, source, error), XlsxValueSave::RequiresRewrite);
    enter(attempted, 0, u"A1", u"23"_s);
    enter(attempted, 0, u"E10", u"42"_s);
    QCOMPARE(saveXlsxValues(path, attempted, source, error), XlsxValueSave::RequiresRewrite);
    ZipPackage untouched;
    QVERIFY2(readZip(path, untouched, error), qPrintable(error));
    QCOMPARE(untouched, updated);

    enter(book, 0, u"C1", {});
    QCOMPARE(saveXlsxValues(path, book, source, error), XlsxValueSave::Saved);
    enter(book, 0, u"C1", u"新内容"_s);
    QCOMPARE(saveXlsxValues(path, book, source, error), XlsxValueSave::Saved);
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QCOMPARE(reopened.sheets.first().cell({0, 2}).value, Value::string(u"新内容"_s));

    updated = source.parts;
    updated[sheetPath].replace(">23</v>", ">77</v>");
    QVERIFY2(writeZip(path, updated, error), qPrintable(error));
    enter(book, 0, u"A1", u"34"_s);
    QCOMPARE(saveXlsxValues(path, book, source, error), XlsxValueSave::Failed);
    QVERIFY(error.contains(u"其他程序"));
    QVERIFY2(readZip(path, untouched, error), qPrintable(error));
    QCOMPARE(untouched, updated);
}

void SpreadsheetTests::namedStylesRoundTrip()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto path = folder.filePath(u"命名样式.xlsx"_s);
    auto book = Workbook::blank();
    enter(book, 0, u"A1", u"42"_s);
    auto &sheet = book.sheets[0];
    sheet.conditionalFormats.append({.range = Range::parse(u"A1"), .kind = ConditionalFormat::Kind::Greater, .first = 5});
    QString error;
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    ZipPackage parts;
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    const auto stylesPath = u"xl/styles.xml"_s;
    const auto themePath = u"xl/theme/theme1.xml"_s;
    const auto sheetPath = u"xl/worksheets/sheet1.xml"_s;
    const QByteArray formatting = R"xml(<x:styleSheet xmlns:x="http://schemas.openxmlformats.org/spreadsheetml/2006/main"
        xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:x14="http://schemas.microsoft.com/office/spreadsheetml/2009/9/main" mc:Ignorable="x14">
      <x:numFmts count="1"><x:numFmt numFmtId="164" formatCode="0.0000"/></x:numFmts>
      <x:fonts count="1"><x:font><x:sz val="11"/><x:color theme="4"/><x:name val="Cambria"/><x:scheme val="major"/></x:font></x:fonts>
      <x:fills count="2"><x:fill><x:patternFill patternType="none"/></x:fill><x:fill><x:patternFill patternType="gray125"/></x:fill></x:fills>
      <x:borders count="1"><x:border><x:left/><x:right/><x:top/><x:bottom/><x:diagonal/></x:border></x:borders>
      <x:cellStyleXfs count="2">
        <x:xf numFmtId="0" fontId="0" fillId="0" borderId="0"/>
        <x:xf numFmtId="164" fontId="0" fillId="0" borderId="0"><x:alignment vertical="center"/></x:xf>
      </x:cellStyleXfs>
      <x:cellXfs count="2">
        <x:xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>
        <x:xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="1" applyNumberFormat="0"/>
      </x:cellXfs>
      <x:cellStyles count="2"><x:cellStyle name="Normal" xfId="0" builtinId="0"/><x:cellStyle name="月度报表" xfId="1"/></x:cellStyles>
      <x:dxfs count="1"><x:dxf><x:fill><x:patternFill><x:bgColor rgb="FF00FF00"/></x:patternFill></x:fill></x:dxf></x:dxfs>
      <x:extLst><x:ext uri="{EB79DEF2-80B8-43E5-95BD-54CBDDF9020C}"><x14:slicerStyles defaultSlicerStyle="SlicerStyleLight1"/></x:ext></x:extLst>
    </x:styleSheet>)xml";
    const QByteArray theme = R"xml(<a:theme xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" name="Report">
       <a:themeElements><a:clrScheme name="Report"><a:accent1><a:srgbClr val="123456"/></a:accent1></a:clrScheme></a:themeElements>
    </a:theme>)xml";
    parts[stylesPath] = formatting;
    parts[themePath] = theme;
    parts[sheetPath].replace("<c r=\"A1\"", "<c r=\"A1\" s=\"1\"");
    parts[u"xl/_rels/workbook.xml.rels"_s].replace("</Relationships>",
        "<Relationship Id=\"reportTheme\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/theme\" Target=\"theme/theme1.xml\"/></Relationships>");
    parts[u"[Content_Types].xml"_s].replace("</Types>",
        "<Override PartName=\"/xl/theme/theme1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.theme+xml\"/></Types>");
    QVERIFY2(writeZip(path, parts, error), qPrintable(error));

    Workbook reopened;
    QVERIFY2(readXlsx(path, reopened, error), qPrintable(error));
    QVERIFY2(reopened.compatibility.isEmpty(), qPrintable(reopened.compatibility.values().join(u'、')));
    const auto cell = reopened.sheets.first().cell({0, 0});
    QCOMPARE(cell.style, 1);
    QCOMPARE(reopened.style(1).numberFormat, u"0.0000"_s);
    QCOMPARE(reopened.style(1).vertical, Qt::AlignVCenter);
    QCOMPARE(reopened.style(1).foreground, QColor(u"#123456"_s));
    enter(reopened, 0, u"A1", u"17"_s);
    QVERIFY2(writeXlsx(path, reopened, calculate(reopened), error), qPrintable(error));
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    QCOMPARE(parts.value(stylesPath), formatting);
    QCOMPARE(parts.value(themePath), theme);

    auto modified = reopened.style(1);
    modified.bold = true;
    modified.horizontal = Qt::AlignRight;
    modified.numberFormat = u"0.00000"_s;
    const auto newStyle = reopened.registerStyle(modified);
    auto newCell = reopened.sheets.first().cell({0, 0});
    newCell.style = newStyle;
    reopened.sheets[0].setCell({0, 1}, newCell);
    reopened.sheets[0].conditionalFormats.append({.range = Range::parse(u"B1"), .kind = ConditionalFormat::Kind::Equal, .first = 17});
    QVERIFY2(writeXlsx(path, reopened, calculate(reopened), error), qPrintable(error));
    QVERIFY2(readXlsx(path, book, error), qPrintable(error));
    QVERIFY2(book.compatibility.isEmpty(), qPrintable(book.compatibility.values().join(u'、')));
    QCOMPARE(book.sheets.first().cell({0, 0}).style, 1);
    QCOMPARE(book.sheets.first().cell({0, 1}).style, newStyle);
    QCOMPARE(book.style(newStyle).numberFormat, modified.numberFormat);
    QVERIFY(book.style(newStyle).bold);
    QCOMPARE(book.style(newStyle).vertical, Qt::AlignVCenter);
    QCOMPARE(book.style(newStyle).foreground, modified.foreground);
    QCOMPARE(book.sheets.first().conditionalFormats.at(0).originalDifferentialId, 0);
    QCOMPARE(book.sheets.first().conditionalFormats.at(1).originalDifferentialId, 1);

    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    const auto outputStyles = parts.value(stylesPath);
    QVERIFY(outputStyles.contains("xfId=\"1\"") && outputStyles.contains("月度报表"));
    QVERIFY(outputStyles.contains("mc:Ignorable=\"x14\"") && outputStyles.contains("x14:slicerStyles"));
    QVERIFY2(writeXlsx(path, book, calculate(book), error), qPrintable(error));
    QVERIFY2(readZip(path, parts, error), qPrintable(error));
    QCOMPARE(parts.value(stylesPath), outputStyles);
}

void SpreadsheetTests::sheetTabLabels()
{
    auto book = Workbook::blank();
    const auto ten = u"一二三四五六七八九十"_s;
    const auto eleven = ten + u"一"_s;
    const auto unicode = u"一二三四五六七八九📊表"_s;
    QVERIFY(book.renameSheet(0, ten));
    QCOMPARE(book.addSheet(eleven), 1);
    QCOMPARE(book.addSheet(unicode), 2);
    QCOMPARE(book.addSheet(u"采购&销售"_s), 3);
    QVERIFY(book.setActiveSheet(0));

    SpreadsheetEditor editor;
    editor.resize(350, 280);
    editor.setWorkbook(book);
    editor.show();
    QVERIFY(QTest::qWaitForWindowExposed(&editor));
    auto *tabs = editor.findChild<QTabBar *>(u"sheetTabs"_s);
    QVERIFY(tabs);
    QCOMPARE(tabs->elideMode(), Qt::ElideNone);
    QVERIFY(tabs->usesScrollButtons());
    QCOMPARE(tabs->tabText(0), ten);
    QCOMPARE(tabs->tabText(1), ten + u'…');
    QCOMPARE(tabs->tabText(2), u"一二三四五六七八九📊…"_s);
    QCOMPARE(tabs->tabText(3), u"采购&&销售"_s);
    QCOMPARE(tabs->tabToolTip(1), eleven);
    QCOMPARE(tabs->tabToolTip(2), unicode);
    QCOMPARE(tabs->tabToolTip(3), u"采购&销售"_s);

    tabs->setCurrentIndex(1);
    QCOMPARE(editor.workbook().sheets.at(editor.workbook().active).name, eleven);
    tabs->setCurrentIndex(2);
    QCOMPARE(editor.workbook().sheets.at(editor.workbook().active).name, unicode);
}

void SpreadsheetTests::bilingualInterface()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto originalFormat = QSettings::defaultFormat();
    const auto originalOrganization = QCoreApplication::organizationName();
    const auto originalLanguage = uiLanguage();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    QCoreApplication::setOrganizationName(u"OwlOfficeSpreadsheetLanguageTest"_s);
    const auto restore = qScopeGuard([&] {
        setUiLanguage(originalLanguage);
        QSettings::setDefaultFormat(originalFormat);
        QCoreApplication::setOrganizationName(originalOrganization);
    });
    saveUiLanguagePreference(UiLanguage::English);
    setUiLanguage(preferredUiLanguage());
    QCOMPARE(uiLanguage(), UiLanguage::English);
    {
        MainWindow window;
        auto *editor = window.findChild<SpreadsheetEditor *>();
        auto *ribbon = window.findChild<QTabBar *>(u"ribbonTabs"_s);
        auto *languages = window.findChild<QMenu *>(u"languageMenu"_s);
        QVERIFY(editor && ribbon && languages);
        QCOMPARE(languages->title(), u"Language"_s);
        QCOMPARE(ribbon->tabText(0), u"Home"_s);
        QCOMPARE(ribbon->tabText(2), u"Formulas"_s);
        QCOMPARE(ribbon->tabText(3), u"Data"_s);
        QCOMPARE(ribbon->tabText(4), u"View"_s);
        QCOMPARE(languages->actions().size(), 2);
        QVERIFY(languages->actions().last()->isChecked());
        QCOMPARE(functionInfo(u"SUM")->description, u"Calculates the sum");
        QCOMPARE(chartKindName(ChartKind::Line), u"Line Chart");
        const auto protectedBook = window.findChild<QLabel *>(u"compatibilityNotice"_s);
        QVERIFY(protectedBook);
        auto book = Workbook::blank();
        enter(book, 0, u"A1", u"中文工作簿"_s);
        enter(book, 0, u"B1", u"=SUM(2,3)"_s);
        book.protectedDocument = true;
        editor->setWorkbook(book);
        QVERIFY(protectedBook->text().contains(u"read-only mode"));
        QCOMPARE(editor->workbook().sheets.first().cell({0, 0}).value, Value::string(u"中文工作簿"_s));
        QCOMPARE(result(editor->workbook(), editor->results(), 0, u"B1"), Value::numeric(5));

        QString restartMessage;
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                restartMessage = dialog->text();
                dialog->accept();
            }
        });
        languages->actions().first()->trigger();
        QVERIFY(restartMessage.contains(u"Restart OwlOffice Spreadsheet"));
        QCOMPARE(preferredUiLanguage(), UiLanguage::SimplifiedChinese);
        QCOMPARE(ribbon->tabText(0), u"Home"_s);
    }
    setUiLanguage(preferredUiLanguage());
    MainWindow window;
    QCOMPARE(window.findChild<QMenu *>(u"languageMenu"_s)->title(), u"语言"_s);
    QCOMPARE(window.findChild<QTabBar *>(u"ribbonTabs"_s)->tabText(0), u"开始"_s);
    QCOMPARE(functionInfo(u"SUM")->description, u"计算总和");
    QCOMPARE(chartKindName(ChartKind::Line), u"折线图");
}

QTEST_MAIN(SpreadsheetTests)
