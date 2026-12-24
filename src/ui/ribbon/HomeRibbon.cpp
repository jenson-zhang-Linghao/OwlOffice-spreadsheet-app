#include "ui/ribbon/Ribbon.h"
#include "ui/UiLanguage.h"
#include "ui/ribbon/BorderMenus.h"
#include "ui/ribbon/ChoiceMenus.h"
#include "ui/ribbon/ColorMenus.h"
#include "ui/ribbon/RibbonWidgets.h"
#include "editor/SpreadsheetEditor.h"
#include "model/HomeFormats.h"
#include "model/NumberFormat.h"

#include <QComboBox>
#include <QLineEdit>
#include <QSignalBlocker>
#include <algorithm>
#include <array>
#include <tuple>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

using namespace ribbon;
using Editor = SpreadsheetEditor;
constexpr std::array FontSizes{8.0, 9.0, 10.0, 10.5, 11.0, 12.0, 14.0, 16.0, 18.0,
                               20.0, 22.0, 24.0, 26.0, 28.0, 32.0, 36.0, 48.0, 60.0, 72.0};

void checkedOptions(QMenu &menu, std::function<QVariant()> current)
{
    QObject::connect(&menu, &QMenu::aboutToShow, &menu, [&menu, current = std::move(current)] {
        const auto active = current();
        for (auto *action : menu.actions()) {
            if (action->isCheckable())
                action->setChecked(action->data() == active);
        }
    });
}

QAction *option(QMenu &menu, QStringView title, const QVariant &value, const std::function<void()> &apply)
{
    auto *action = menu.addAction(title.toString(), &menu, apply);
    action->setCheckable(true);
    action->setData(value);
    return action;
}

QString accounting(QStringView symbol)
{
    return u"_(%1* #,##0.00_);_(%1* (#,##0.00);_(%1* \"-\"??_);_(@_)"_s.arg(symbol);
}

}

void Ribbon::buildHome(QHBoxLayout *page)
{
    const auto compactGroup = [page](const QString &name) { return group(page, name, false); };
    const auto control = [this](QLayout *layout, const QString &label, QStringView art,
                                const std::function<void()> &command = {}, Button kind = Button::Icon,
                                bool check = false, bool edit = true) {
        auto *button = tool(layout, label, label, command, check, art, kind);
        if (edit)
            m_editControls.append(button);
        return button;
    };
    const auto combo = [&](QLayout *layout, const QString &label, const QString &art, Button kind = Button::Large) {
        return ribbon::menu(control(layout, label, art, {}, kind));
    };
    const auto applyNumber = [this](const QString &code) {
        m_editor.format(uiText(u"设置数字格式"), [&](CellStyle &style) { style.numberFormat = code; });
    };

    auto *clipboard = row(compactGroup(uiText(u"剪贴板")));
    auto *paste = ribbon::menu(control(clipboard, uiText(u"粘贴"), u"paste", [this] { m_editor.paste(); }, Button::Large), true);
    for (const auto &[label, mode] : {std::pair{uiTextView(u"粘贴值"), Editor::PasteMode::Values},
         {uiTextView(u"粘贴公式"), Editor::PasteMode::Formulas}, {uiTextView(u"粘贴格式"), Editor::PasteMode::Format},
         {uiTextView(u"转置粘贴"), Editor::PasteMode::Transpose}, {uiTextView(u"从系统剪贴板粘贴"), Editor::PasteMode::Text}}) {
        paste->addAction(QString(label), this, [this, mode] { m_editor.pasteSpecial(mode); });
    }
    auto *clipTools = new QVBoxLayout;
    clipTools->setSpacing(1);
    clipboard->addLayout(clipTools);
    control(clipTools, uiText(u"剪切"), u"cut", [this] { m_editor.copy(true); }, Button::Text);
    auto *copy = ribbon::menu(control(clipTools, uiText(u"复制"), u"copy",
        [this] { m_editor.copy(); }, Button::Text, false, false), true);
    copy->addAction(uiText(u"仅复制可见单元格"), &m_editor, &Editor::copyVisibleCells);
    m_painter = control(clipTools, uiText(u"格式刷"), u"formatPainter", [this] { m_editor.toggleFormatPainter(); }, Button::Text, true);

    auto *fonts = compactGroup(uiText(u"字体"));
    auto *font = row(fonts);
    m_font = ChoiceMenus::createFontMenu();
    m_size = ChoiceMenus::createSizeMenu();
    m_size->setEditable(true);
    m_size->setInsertPolicy(QComboBox::NoInsert);
    for (const auto size : FontSizes)
        m_size->addItem(QString::number(size), size);
    font->addWidget(m_font);
    font->addWidget(m_size);
    m_editControls.append({m_font, m_size});
    const auto applyFont = [this](int index) {
        const auto family = m_font->itemData(index).toString();
        if (!family.isEmpty())
            m_editor.format(uiText(u"设置字体"), [&](CellStyle &style) { style.family = family; });
        m_font->lineEdit()->setModified(false);
        syncSelection();
        m_editor.focusGrid();
    };
    connect(m_font, &QComboBox::activated, this, applyFont);
    connect(m_font->lineEdit(), &QLineEdit::returnPressed, this, [this, applyFont] {
        const auto typed = m_font->currentText().trimmed();
        auto index = m_font->findText(typed, Qt::MatchFixedString);
        if (index < 0)
            index = m_font->findData(typed, Qt::UserRole, Qt::MatchFixedString);
        applyFont(index);
    });
    connect(m_font->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        if (!m_font->lineEdit()->isModified())
            return;
        m_font->lineEdit()->setModified(false);
        syncSelection();
    });
    const auto applySize = [this](double value) {
        if (value >= 1 && value <= 409)
            m_editor.format(uiText(u"设置字号"), [value](CellStyle &style) { style.pointSize = value; });
        syncSelection();
        m_editor.focusGrid();
    };
    connect(m_size, &QComboBox::activated, this, [this, applySize](int index) {
        applySize(m_size->itemData(index).toDouble());
    });
    connect(m_size->lineEdit(), &QLineEdit::returnPressed, this, [this, applySize] {
        applySize(m_size->currentText().trimmed().toDouble());
    });
    for (const bool increase : {true, false}) {
        control(font, increase ? uiText(u"增大字号") : uiText(u"减小字号"), increase ? u"growFont" : u"shrinkFont",
            [this, increase, applySize] {
                const auto current = m_editor.currentStyle().pointSize;
                const auto next = increase ? std::upper_bound(FontSizes.cbegin(), FontSizes.cend(), current)
                    : std::lower_bound(FontSizes.cbegin(), FontSizes.cend(), current);
                if (increase ? next != FontSizes.cend() : next != FontSizes.cbegin())
                    applySize(increase ? *next : *std::prev(next));
            });
    }
    auto *fontActions = row(fonts);
    const auto toggle = [&](const QString &label, QStringView art, bool CellStyle::*field) {
        auto *button = control(fontActions, label, art, {}, Button::Icon, true);
        connect(button, &QToolButton::clicked, this, [this, field, label](bool checked) {
            m_editor.format(label, [=](CellStyle &style) {
                style.*field = checked;
                if (field == &CellStyle::bold)
                    style.explicitBold = true;
            });
        });
        return button;
    };
    m_bold = toggle(uiText(u"加粗"), u"bold", &CellStyle::bold);
    m_italic = toggle(uiText(u"倾斜"), u"italic", &CellStyle::italic);
    m_strike = toggle(uiText(u"删除线"), u"strike", &CellStyle::strike);
    const auto underline = [this](int mode) {
        m_editor.format(uiText(u"设置下划线"), [mode](CellStyle &style) {
            style.underline = mode != 0;
            style.doubleUnderline = mode == 2;
        });
    };
    m_underline = control(fontActions, uiText(u"下划线"), u"underline", [this, underline] {
        underline(m_editor.currentStyle().underline ? 0 : 1);
    }, Button::Icon, true);
    auto *under = ribbon::menu(m_underline, true);
    option(*under, uiTextView(u"单下划线"), 1, [underline] { underline(1); });
    option(*under, uiTextView(u"双下划线"), 2, [underline] { underline(2); });
    option(*under, uiTextView(u"取消下划线"), 0, [underline] { underline(0); });
    checkedOptions(*under, [this] {
        const auto style = m_editor.currentStyle();
        return style.doubleUnderline ? 2 : style.underline ? 1 : 0;
    });

    auto *border = control(fontActions, uiText(u"边框"), u"border");
    configureBorderMenu(*border, m_editor);

    for (bool fill : {true, false}) {
        const auto name = fill ? uiText(u"填充颜色") : uiText(u"字体颜色");
        const QStringView artwork = fill ? u"charShading" : u"fontColor";
        auto *button = control(fontActions, name, artwork);
        configureColorButton(*button, artwork, QColor(fill ? u"#ffff00"_s : u"#c00000"_s),
                             fill ? uiText(u"无填充") : uiText(u"自动颜色"), [this, fill] {
            const auto style = m_editor.currentStyle();
            return fill ? style.background : style.foreground;
        }, [this, fill, name](QColor value) {
            m_editor.format(name, [&](CellStyle &style) { (fill ? style.background : style.foreground) = value; });
            m_editor.focusGrid();
        });
    }

    auto *alignment = compactGroup(uiText(u"对齐方式"));
    auto *vertical = row(alignment);
    auto *horizontal = row(alignment);
    for (const auto &[label, art, mode] : {std::tuple{uiTextView(u"顶端对齐"), u"valignTop", Qt::AlignTop},
            {uiTextView(u"垂直居中"), u"valignMiddle", Qt::AlignVCenter}, {uiTextView(u"底端对齐"), u"valignBottom", Qt::AlignBottom},
            {uiTextView(u"左对齐"), u"alignLeft", Qt::AlignLeft}, {uiTextView(u"居中"), u"alignCenter", Qt::AlignHCenter},
            {uiTextView(u"右对齐"), u"alignRight", Qt::AlignRight}}) {
        const bool isVertical = Qt::Alignment(mode).testAnyFlags(Qt::AlignVertical_Mask);
        auto *button = control(isVertical ? vertical : horizontal, QString(label), art, {}, Button::Icon, true);
        m_alignment.insert(mode, button);
        connect(button, &QToolButton::clicked, this, [=, this] {
            m_editor.format(QString(label), [=](CellStyle &style) { (isVertical ? style.vertical : style.horizontal) = mode; });
            syncSelection();
        });
    }
    auto *rotation = ribbon::menu(control(vertical, uiText(u"文字方向"), u"textDirection"));
    for (const auto &[label, angle] : {std::pair{uiTextView(u"横排文字"), 0}, {uiTextView(u"逆时针旋转 45°"), 45}, {uiTextView(u"顺时针旋转 45°"), -45},
                                          {uiTextView(u"向上旋转 90°"), 90}, {uiTextView(u"向下旋转 90°"), -90}, {uiTextView(u"竖排文字"), 255}}) {
        option(*rotation, label, angle, [this, angle] {
            m_editor.format(uiText(u"文字方向"), [angle](CellStyle &style) { style.rotation = angle; });
        });
    }
    checkedOptions(*rotation, [this] { return m_editor.currentStyle().rotation; });
    m_wrap = control(vertical, uiText(u"自动换行"), u"wrap", {}, Button::Text, true);
    connect(m_wrap, &QToolButton::clicked, this, [this](bool enabled) {
        m_editor.format(uiText(u"自动换行"), [enabled](CellStyle &style) { style.wrap = enabled; });
    });
    for (int amount : {-1, 1}) {
        control(horizontal, amount > 0 ? uiText(u"增加缩进") : uiText(u"减少缩进"), amount > 0 ? u"indentMore" : u"indentLess",
            [this, amount] { m_editor.format(uiText(u"设置缩进"), [amount](CellStyle &style) {
                style.indent = qBound(0, style.indent + amount, 15);
                if (!style.horizontal)
                    style.horizontal = Qt::AlignLeft;
            }); });
    }
    auto *merge = ribbon::menu(control(horizontal, uiText(u"合并后居中"), u"merge",
        [this] { m_editor.mergeCells(true, false); }, Button::Text), true);
    merge->addAction(uiText(u"合并后居中"), this, [this] { m_editor.mergeCells(true, false); });
    merge->addAction(uiText(u"跨列合并"), this, [this] { m_editor.mergeCells(false, true); });
    merge->addAction(uiText(u"合并单元格"), &m_editor, &Editor::mergeSelection);
    merge->addAction(uiText(u"取消合并单元格"), &m_editor, &Editor::unmergeSelection);

    auto *numbers = compactGroup(uiText(u"数字"));
    constexpr int ExampleRole = Qt::UserRole + 3;
    m_format = ChoiceMenus::createNumberMenu([this](QComboBox &menu) {
        const auto value = m_editor.currentValue();
        const auto date1904 = m_editor.workbook().date1904;
        for (int i = 0; i < menu.count(); ++i) {
            const auto code = menu.itemData(i);
            if (!code.isValid())
                continue;
            const auto example = value.type == Value::Number || (code == u"@"_s && value.type == Value::Text)
                ? value : Value::numeric(menu.itemData(i, ExampleRole).toDouble());
            const auto sample = displayValue(example, CellStyle{.numberFormat = code.toString()}, date1904);
            menu.setItemData(i, sample, ChoiceMenus::SampleRole);
            menu.setItemData(i, u"%1    %2"_s.arg(menu.itemText(i), sample), Qt::AccessibleTextRole);
        }
    });
    for (const auto &[label, code, sample] : {std::tuple{uiTextView(u"常规"), u"", 1234.56},
        {uiTextView(u"数值"), u"0.00", 1234.56}, {uiTextView(u"货币"), u"¥#,##0.00", 1234.56}, {uiTextView(u"会计专用"), u"accounting", 1234.56},
        {uiTextView(u"千位分隔"), u"#,##0.00", 1234.56}, {uiTextView(u"短日期"), u"yyyy/m/d", 45658.0},
        {uiTextView(u"长日期"), u"yyyy\"年\"m\"月\"d\"日\"", 45658.0}, {uiTextView(u"时间"), u"h:mm:ss", 0.575},
        {uiTextView(u"百分比"), u"0.00%", 0.1567}, {uiTextView(u"分数"), u"# ?/?", 1.25},
        {uiTextView(u"科学记数"), u"0.00E+00", 1234.56}, {uiTextView(u"文本"), u"@", 1234.56}}) {
        const auto entry = code == QStringView(u"accounting") ? accounting(u"¥") : QString(code);
        m_format->addItem(QString(label), entry);
        m_format->setItemData(m_format->count() - 1, sample, ExampleRole);
    }
    m_format->addItem(uiText(u"更多数字格式…"));
    row(numbers)->addWidget(m_format);
    m_editControls.append(m_format);
    connect(m_format, &QComboBox::activated, this, [this, applyNumber](int index) {
        const auto code = m_format->itemData(index);
        if (code.isValid()) applyNumber(code.toString());
        else m_editor.formatCellsDialog();
        syncSelection();
        m_editor.focusGrid();
    });
    auto *numeric = row(numbers);
    auto *currencies = ribbon::menu(control(numeric, uiText(u"会计数字格式"), u"currency",
        [applyNumber] { applyNumber(accounting(u"¥")); }), true);
    for (const auto &[label, code] : {std::pair{uiTextView(u"人民币 ¥"), u"¥"}, {uiTextView(u"美元 $"), u"$"}, {uiTextView(u"欧元 €"), u"€"}})
        currencies->addAction(QString(label), this, [applyNumber, code] { applyNumber(accounting(code)); });
    control(numeric, uiText(u"百分比样式"), u"percent", [applyNumber] { applyNumber(u"0.00%"_s); });
    control(numeric, uiText(u"千位分隔样式"), u"comma", [applyNumber] { applyNumber(u"#,##0.00"_s); });
    for (int amount : {1, -1}) {
        control(numeric, amount > 0 ? uiText(u"增加小数位数") : uiText(u"减少小数位数"), amount > 0 ? u"decMore" : u"decLess",
            [this, amount] { m_editor.format(uiText(u"设置小数位数"), [amount](CellStyle &style) {
                style.numberFormat = adjustedDecimals(style.numberFormat, amount);
            }); });
    }

    auto *styles = compactGroup(uiText(u"样式"));
    styles->setSpacing(2);
    const auto styleMenu = [&](const QString &label, QStringView artwork) {
        auto *button = control(styles, label, artwork, {}, Button::Text);
        button->setProperty("ribbonCompactMenu", true);
        button->setIconSize(QSize(16, 16));
        button->setFixedHeight(22);
        button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
        auto *popup = ribbon::menu(button);
        if (uiLanguage() == UiLanguage::SimplifiedChinese)
            button->setMinimumWidth(0);
        return popup;
    };
    auto *conditional = styleMenu(uiText(u"条件格式"), u"conditionalFormat");
    using Kind = ConditionalFormat::Kind;
    for (const auto &[label, kind] : {std::pair{uiTextView(u"大于…"), Kind::Greater}, {uiTextView(u"小于…"), Kind::Less},
        {uiTextView(u"介于…"), Kind::Between}, {uiTextView(u"等于…"), Kind::Equal}, {uiTextView(u"文本包含…"), Kind::Text},
        {uiTextView(u"重复值"), Kind::Duplicate}, {uiTextView(u"红黄绿色阶"), Kind::ColorScale}}) {
        conditional->addAction(QString(label), this, [this, kind] { m_editor.condition(kind); });
    }
    conditional->addSeparator();
    conditional->addAction(uiText(u"清除选区规则"), this, [this] { m_editor.clearConditions(false); });
    conditional->addAction(uiText(u"清除整张表的规则"), this, [this] { m_editor.clearConditions(true); });
    conditional->addAction(uiText(u"新建规则…"), &m_editor, &SpreadsheetEditor::newCondition);
    conditional->addAction(uiText(u"管理规则…"), &m_editor, &SpreadsheetEditor::manageConditions);
    auto *tables = styleMenu(uiText(u"套用表格格式"), u"tableFormat");
    for (const auto &[label, theme] : {std::pair{uiTextView(u"绿色条纹表格"), u"TableStyleMedium4"},
            {uiTextView(u"蓝色条纹表格"), u"TableStyleMedium2"}, {uiTextView(u"紫色条纹表格"), u"TableStyleMedium5"}}) {
        const auto color = tableColors(theme).first;
        tables->addAction(swatch(color), QString(label), this, [this, theme] { m_editor.tableStyle(QString(theme)); });
    }
    auto *presets = styleMenu(uiText(u"单元格样式"), u"cellFormat");
    presets->addAction(uiText(u"常规"), this, [this] { m_editor.clear(Editor::ClearMode::Formats); });
    for (const auto &[label, background, foreground] : {std::tuple{uiTextView(u"好"), u"#dff2e4", u"#176344"},
            {uiTextView(u"适中"), u"#fbefca", u"#764e12"}, {uiTextView(u"差"), u"#fce0e4", u"#992037"}}) {
        const QColor fill{QString(background)};
        const QColor color{QString(foreground)};
        presets->addAction(swatch(fill), QString(label), this, [this, fill, color] {
            m_editor.format(uiText(u"应用单元格样式"), [=](CellStyle &style) { style.background = fill; style.foreground = color; });
        });
    }

    auto *cells = row(compactGroup(uiText(u"单元格")));
    auto *insert = combo(cells, uiText(u"插入"), u"insertCells"_s);
    insert->addAction(uiText(u"插入工作表行"), this, [this] { m_editor.changeAxis(true, true); });
    insert->addAction(uiText(u"插入工作表列"), this, [this] { m_editor.changeAxis(false, true); });
    insert->addAction(uiText(u"插入工作表"), &m_editor, &Editor::addSheet);
    insert->addAction(icon(u"appendRow"), uiText(u"在下方追加行"), &m_editor, &Editor::appendRows);
    auto *remove = combo(cells, uiText(u"删除"), u"deleteCells"_s);
    remove->addAction(uiText(u"删除工作表行"), this, [this] { m_editor.changeAxis(true, false); });
    remove->addAction(uiText(u"删除工作表列"), this, [this] { m_editor.changeAxis(false, false); });
    remove->addAction(uiText(u"删除工作表"), &m_editor, &Editor::deleteSheet);
    auto *size = combo(cells, uiText(u"格式"), u"cellFormat"_s);
    size->addAction(uiText(u"单元格大小"))->setEnabled(false);
    size->addAction(uiText(u"行高…"), this, [this] { m_editor.dimensionSize(true, false); });
    size->addAction(uiText(u"自动调整行高"), this, [this] { m_editor.dimensionSize(true, true); });
    size->addAction(uiText(u"列宽…"), this, [this] { m_editor.dimensionSize(false, false); });
    size->addAction(uiText(u"自动调整列宽"), this, [this] { m_editor.dimensionSize(false, true); });
    size->addSeparator();
    size->addAction(uiText(u"可见性"))->setEnabled(false);
    auto *visibility = size->addMenu(uiText(u"隐藏与取消隐藏"));
    visibility->addAction(uiText(u"隐藏行"), this, [this] { m_editor.hideAxis(true, true); });
    visibility->addAction(uiText(u"取消隐藏行"), this, [this] { m_editor.hideAxis(true, false); });
    visibility->addAction(uiText(u"隐藏列"), this, [this] { m_editor.hideAxis(false, true); });
    visibility->addAction(uiText(u"取消隐藏列"), this, [this] { m_editor.hideAxis(false, false); });
    visibility->addAction(uiText(u"隐藏工作表"), &m_editor, &Editor::hideSheet);
    visibility->addAction(uiText(u"取消隐藏工作表…"), &m_editor, &Editor::unhideSheet);
    size->addSeparator();
    size->addAction(uiText(u"工作表"))->setEnabled(false);
    size->addAction(uiText(u"重命名工作表…"), &m_editor, &Editor::renameSheet);
    size->addAction(icon(u"freeze"), uiText(u"冻结或取消冻结窗格"), &m_editor, &Editor::toggleFreeze);
    size->addSeparator();
    size->addAction(icon(u"cellFormat"), uiText(u"设置单元格格式…"), &m_editor, &Editor::formatCellsDialog);

    auto *editing = row(compactGroup(uiText(u"编辑")));
    auto *quick = new QVBoxLayout;
    quick->setSpacing(1);
    editing->addLayout(quick);
    auto *sum = ribbon::menu(control(quick, uiText(u"自动求和"), u"sigma", [this] { m_editor.autoSum(u"SUM"_s); }, Button::Text), true);
    for (const auto &[label, function] : {std::pair{uiTextView(u"求和"), u"SUM"}, {uiTextView(u"平均值"), u"AVERAGE"}, {uiTextView(u"计数"), u"COUNT"},
            {uiTextView(u"最大值"), u"MAX"}, {uiTextView(u"最小值"), u"MIN"}}) {
        sum->addAction(QString(label), this, [this, function] { m_editor.autoSum(QString(function)); });
    }
    auto *fill = ribbon::menu(control(quick, uiText(u"填充"), u"fillDown", {}, Button::Text));
    using Fill = Editor::FillDirection;
    for (const auto &[label, mode] : {std::pair{uiTextView(u"向下填充"), Fill::Down}, {uiTextView(u"向右填充"), Fill::Right},
                                      {uiTextView(u"向上填充"), Fill::Up}, {uiTextView(u"向左填充"), Fill::Left}, {uiTextView(u"填充序列"), Fill::Series}})
        fill->addAction(QString(label), this, [this, mode] { m_editor.fill(mode); });
    fill->addSeparator();
    fill->addAction(uiText(u"批量输入…"), &m_editor, &Editor::inputSelectionDialog);
    auto *clear = ribbon::menu(control(quick, uiText(u"清除"), u"clear", {}, Button::Text));
    using Clear = Editor::ClearMode;
    for (const auto &[label, mode] : {std::pair{uiTextView(u"清除全部"), Clear::All}, {uiTextView(u"清除格式"), Clear::Formats},
                                      {uiTextView(u"清除内容"), Clear::Contents}, {uiTextView(u"清除批注和注释"), Clear::Notes}})
        clear->addAction(mode == Clear::Notes ? icon(u"deleteComment") : QIcon{}, QString(label), this,
                         [this, mode] { m_editor.clear(mode); });
    auto *sort = combo(editing, uiText(u"排序和筛选"), u"sortFilter"_s);
    sort->addAction(uiText(u"升序"), this, [this] { m_editor.sortSelection(false); });
    sort->addAction(uiText(u"降序"), this, [this] { m_editor.sortSelection(true); });
    sort->addAction(uiText(u"筛选…"), &m_editor, &Editor::filterSelection);
    sort->addAction(uiText(u"清除筛选条件"), &m_editor, &Editor::clearFilter);
    sort->addAction(uiText(u"取消筛选"), &m_editor, &Editor::removeFilter);
    sort->addAction(uiText(u"重新应用"), &m_editor, &Editor::recalculate);
    auto *find = ribbon::menu(control(editing, uiText(u"查找和选择"), u"find", {}, Button::Large, false, false));
    find->addAction(icon(u"find"), uiText(u"查找…"), this, [this] { m_editor.findReplace(false); });
    find->addAction(icon(u"replace"), uiText(u"替换…"), this, [this] { m_editor.findReplace(true); });
    find->addAction(uiText(u"定位到单元格…"), &m_editor, &Editor::goToDialog);
    find->addAction(uiText(u"选择公式"), this, [this] { m_editor.selectKind(Editor::SelectKind::Formulas); });
    find->addAction(uiText(u"选择常量"), this, [this] { m_editor.selectKind(Editor::SelectKind::Constants); });
    find->addAction(uiText(u"选择空值"), this, [this] { m_editor.selectKind(Editor::SelectKind::Blanks); });
    auto *addons = ribbon::menu(control(row(group(page, uiText(u"加载项"))), uiText(u"内置加载项"), u"addIns",
                                      {}, Button::Large, false, false));
    addons->addAction(uiText(u"清理选区文本空格"), &m_editor, &Editor::trimSelection);
    addons->addAction(uiText(u"查看当前公式的引用"), &m_editor, &Editor::showReferences);
}

}
