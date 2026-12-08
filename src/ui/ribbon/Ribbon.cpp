#include "ui/ribbon/Ribbon.h"
#include "ui/UiLanguage.h"
#include "editor/SpreadsheetEditor.h"
#include "ui/ribbon/RibbonWidgets.h"
#include "ui/ribbon/RibbonScrollArea.h"
#include "ui/ribbon/ChoiceMenus.h"
#include "model/NumberFormat.h"

#include <QAction>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace hump {
using namespace ribbon;
namespace {

const QColor QuickIconColor(u"#31574a"_s);

class WorkbookMark final : public QWidget
{
public:
    explicit WorkbookMark(QWidget *parent) : QWidget(parent)
    {
        setObjectName(u"workbookMark"_s);
        setFixedSize(27, 27);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        window()->windowIcon().paint(&painter, rect());
    }
};

QHBoxLayout *page(QTabBar *tabs, QStackedWidget *pages, const QString &title)
{
    tabs->addTab(title);
    auto *scroll = new RibbonScrollArea;
    scroll->setObjectName(u"ribbonScroll"_s);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget;
    content->setObjectName(u"ribbonPage"_s);
    auto *layout = new QHBoxLayout(content);
    layout->setContentsMargins(5, 4, 8, 2);
    layout->setSpacing(0);
    layout->setAlignment(Qt::AlignLeft);
    scroll->setWidget(content);
    pages->addWidget(scroll);
    return layout;
}

int numberFormatIndex(const QComboBox &menu, const QString &code)
{
    const int exact = menu.findData(code);
    if (exact >= 0)
        return exact;
    const int id = builtinNumberFormatId(code);
    // Keep the workbook's original format code. These rows describe common variants.
    if (code.startsWith(u"_(") && code.contains(u'*'))
        return menu.findText(uiText(u"会计专用"));
    if ((id >= 14 && id <= 17) || code == u"yyyy-mm-dd")
        return menu.findData(u"yyyy/m/d"_s);
    if ((id >= 18 && id <= 21) || (id >= 45 && id <= 47))
        return menu.findData(u"h:mm:ss"_s);
    if (id == 12 || id == 13)
        return menu.findData(u"# ?/?"_s);
    if (id == 11 || id == 48)
        return menu.findData(u"0.00E+00"_s);
    if (id >= 37 && id <= 40)
        return menu.findData(u"#,##0.00"_s);
    static const QRegularExpression simple(u"^(?:0|#,##0|[¥￥$€£]#,##0)(?:\\.[0#]+)?%?$"_s);
    if (!simple.match(code).hasMatch())
        return -1;
    if (code.endsWith(u'%'))
        return menu.findData(u"0.00%"_s);
    if (code.startsWith(u'0'))
        return menu.findData(u"0.00"_s);
    return menu.findData(code.startsWith(u'#') ? u"#,##0.00"_s : u"¥#,##0.00"_s);
}

}

Ribbon::Ribbon(SpreadsheetEditor &editor, const QList<QAction *> &fileActions,
               const std::function<void(QMenu &)> &populateRecent, QWidget *parent)
    : QWidget(parent), m_editor(editor)
{
    setObjectName(u"spreadsheetRibbon"_s);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *top = new QFrame(this);
    top->setObjectName(u"ribbonTop"_s);
    auto *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(12, 5, 12, 0);
    topLayout->setSpacing(9);
    topLayout->addWidget(new WorkbookMark(top));
    auto *tabs = new QTabBar(top);
    tabs->setObjectName(u"ribbonTabs"_s);
    tabs->setAccessibleName(uiText(u"功能区选项卡"));
    tabs->setExpanding(false);
    tabs->setUsesScrollButtons(false);
    tabs->setElideMode(Qt::ElideNone);
    tabs->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    tabs->setDrawBase(false);
    topLayout->addWidget(tabs);
    topLayout->addStretch();
    auto *quick = new QHBoxLayout;
    quick->setSpacing(4);
    topLayout->addLayout(quick);
    const auto quickButton = [top, quick] {
        auto *button = new QToolButton(top);
        button->setIconSize(QSize(17, 17));
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setFocusPolicy(Qt::TabFocus);
        button->setProperty("quickFile", true);
        button->setFixedSize(31, 28);
        quick->addWidget(button);
        return button;
    };
    const QStringView icons[] = {u"undo", u"redo", u"fileNew", u"fileOpen", u"fileSave"};
    for (qsizetype index = 0; index < fileActions.size(); ++index) {
        auto *action = fileActions.at(index);
        if (index < qsizetype(std::size(icons)))
            action->setIcon(tintedIcon(icons[index], QuickIconColor));
        const auto label = action->text().remove(u'&').remove(u'…');
        action->setToolTip(action->shortcut().isEmpty() ? label
            : u"%1 (%2)"_s.arg(label, action->shortcut().toString(QKeySequence::NativeText)));
        auto *button = quickButton();
        button->setDefaultAction(action);
        button->setAccessibleName(label);
    }
    auto *recent = quickButton();
    recent->setObjectName(u"recentWorkbooksButton"_s);
    recent->setIcon(tintedIcon(u"recentFiles", QuickIconColor));
    recent->setAccessibleName(uiText(u"最近打开"));
    recent->setToolTip(uiText(u"最近打开"));
    auto *recentMenu = ribbon::menu(recent);
    recent->setFixedSize(31, 28);
    recentMenu->setObjectName(u"quickRecentWorkbooksMenu"_s);
    connect(recentMenu, &QMenu::aboutToShow, recentMenu, [recentMenu, populateRecent] { populateRecent(*recentMenu); });
    layout->addWidget(top);
    auto *pages = new QStackedWidget(this);
    pages->setObjectName(u"ribbonPages"_s);
    layout->addWidget(pages);

    auto *home = page(tabs, pages, uiText(u"开始"));
    buildHome(home);

    auto *insert = page(tabs, pages, uiText(u"插入"));
    auto *formula = page(tabs, pages, uiText(u"公式"));
    const int formulaIndex = tabs->count() - 1;
    auto *table = row(group(insert, uiText(u"表格"), false));
    m_editControls.append(tool(table, uiText(u"表格"), uiText(u"创建表格"),
        [this] { m_editor.insertTable(); }, false, u"tableFormat", Button::Large));
    auto *illustrations = row(group(insert, uiText(u"插图"), false));
    auto *picture = tool(illustrations, uiText(u"图片"), uiText(u"插入图片"),
        [this] { m_editor.insertPicture(); }, false, u"picture", Button::Large);
    m_editControls.append(picture);
    auto *pictureMenu = menu(picture, true);
    pictureMenu->addAction(icon(u"picture"), uiText(u"从本机插入图片…"), &m_editor, &SpreadsheetEditor::insertPicture);
    pictureMenu->addAction(icon(u"deleteCells"), uiText(u"按锚点单元格删除图片"), &m_editor, &SpreadsheetEditor::removePicture);

    buildChartGroup(insert);

    auto *references = row(group(insert, uiText(u"备注和公式"), false));
    m_editControls.append(tool(references, uiText(u"备注"), uiText(u"插入或编辑备注"),
        [this] { m_editor.editNote(); }, false, u"comment", Button::Large));
    tool(references, uiText(u"公式"), uiText(u"切换到公式选项卡"),
        [tabs, formulaIndex] { tabs->setCurrentIndex(formulaIndex); }, false, u"sigma", Button::Large);

    auto *sheets = row(group(insert, uiText(u"工作表和行列"), false));
    auto *addSheet = tool(sheets, uiText(u"新增工作表"), uiText(u"新增工作表"),
        [this] { m_editor.addSheet(); }, false, u"fileNew", Button::Large);
    addSheet->setIcon(tintedIcon(u"fileNew", QColor(u"#345347"_s)));
    m_editControls.append(addSheet);
    auto *structure = tool(sheets, uiText(u"行和列"), uiText(u"插入或删除行和列"), {}, false, u"insertCells", Button::Large);
    m_editControls.append(structure);
    auto *structureMenu = menu(structure);
    structureMenu->addAction(icon(u"insertCells"), uiText(u"插入行"), this, [this] { m_editor.changeAxis(true, true); });
    structureMenu->addAction(icon(u"insertCells"), uiText(u"插入列"), this, [this] { m_editor.changeAxis(false, true); });
    structureMenu->addSeparator();
    structureMenu->addAction(icon(u"deleteCells"), uiText(u"删除行"), this, [this] { m_editor.changeAxis(true, false); });
    structureMenu->addAction(icon(u"deleteCells"), uiText(u"删除列"), this, [this] { m_editor.changeAxis(false, false); });

    buildFormulas(formula);

    auto *data = page(tabs, pages, uiText(u"数据"));
    buildData(data);

    buildView(page(tabs, pages, uiText(u"视图")));

    const auto switchPage = [pages, home](int index) {
        pages->setCurrentIndex(index);
        pages->setFixedHeight(index == 0 ? home->minimumSize().height() : 101);
    };
    connect(tabs, &QTabBar::currentChanged, pages, switchPage);
    switchPage(tabs->currentIndex());

    connect(&m_editor, &SpreadsheetEditor::selectionUpdated, this, &Ribbon::syncSelection);
    connect(&m_editor, &SpreadsheetEditor::workbookUpdated, this, &Ribbon::syncSelection);
    syncSelection();
}

void Ribbon::syncSelection()
{
    const auto &book = m_editor.workbook();
    const auto style = m_editor.currentStyle();
    for (auto *control : m_editControls)
        control->setEnabled(!book.protectedDocument);
    for (auto *control : m_chartControls)
        control->setEnabled(!book.protectedDocument && m_editor.hasSelectedChart());
    const QSignalBlocker fontSignal(m_font);
    const QSignalBlocker sizeSignal(m_size);
    const QSignalBlocker formatSignal(m_format);
    if (!m_font->lineEdit()->isModified())
        ChoiceMenus::syncFont(*m_font, style.family.isEmpty() ? u"Arial"_s : style.family);
    ChoiceMenus::syncSize(*m_size, style.pointSize);
    const auto code = numberFormatKind(style.numberFormat) == NumberFormatKind::General ? QString{} : style.numberFormat;
    const auto index = numberFormatIndex(*m_format, code);
    m_format->setItemText(m_format->count() - 1, index < 0 ? uiText(u"自定义格式…") : uiText(u"更多数字格式…"));
    m_format->setCurrentIndex(index < 0 ? m_format->count() - 1 : index);
    m_format->setToolTip(code.isEmpty() ? m_format->currentText() : code);
    m_bold->setChecked(style.bold);
    m_italic->setChecked(style.italic);
    m_underline->setChecked(style.underline);
    m_strike->setChecked(style.strike);
    m_painter->setChecked(m_editor.formatPainterActive());
    m_wrap->setChecked(style.wrap);
    for (auto it = m_alignment.cbegin(); it != m_alignment.cend(); ++it)
        it.value()->setChecked(it.key() == style.horizontal || it.key() == style.vertical);
    m_formulas->setChecked(m_editor.showsFormulas());
    syncView();
}

}
