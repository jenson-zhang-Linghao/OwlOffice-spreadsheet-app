#include "ui/ribbon/Ribbon.h"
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
        m_editor.format(u"设置数字格式"_s, [&](CellStyle &style) { style.numberFormat = code; });
    };

    auto *clipboard = row(compactGroup(u"剪贴板"_s));
    auto *paste = ribbon::menu(control(clipboard, u"粘贴"_s, u"paste", [this] { m_editor.paste(); }, Button::Large), true);
    for (const auto &[label, mode] : {std::pair{u"粘贴值", Editor::PasteMode::Values},
         {u"粘贴公式", Editor::PasteMode::Formulas}, {u"粘贴格式", Editor::PasteMode::Format},
         {u"转置粘贴", Editor::PasteMode::Transpose}, {u"从系统剪贴板粘贴", Editor::PasteMode::Text}}) {
        paste->addAction(QString(label), this, [this, mode] { m_editor.pasteSpecial(mode); });
    }
    auto *clipTools = new QVBoxLayout;
    clipTools->setSpacing(1);
    clipboard->addLayout(clipTools);
    control(clipTools, u"剪切"_s, u"cut", [this] { m_editor.copy(true); }, Button::Text);
    control(clipTools, u"复制"_s, u"copy", [this] { m_editor.copy(); }, Button::Text, false, false);
    m_painter = control(clipTools, u"格式刷"_s, u"formatPainter", [this] { m_editor.toggleFormatPainter(); }, Button::Text, true);

    auto *fonts = compactGroup(u"字体"_s);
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
            m_editor.format(u"设置字体"_s, [&](CellStyle &style) { style.family = family; });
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
            m_editor.format(u"设置字号"_s, [value](CellStyle &style) { style.pointSize = value; });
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
        control(font, increase ? u"增大字号"_s : u"减小字号"_s, increase ? u"growFont" : u"shrinkFont",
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
    m_bold = toggle(u"加粗"_s, u"bold", &CellStyle::bold);
    m_italic = toggle(u"倾斜"_s, u"italic", &CellStyle::italic);
    m_strike = toggle(u"删除线"_s, u"strike", &CellStyle::strike);
    const auto underline = [this](int mode) {
        m_editor.format(u"设置下划线"_s, [mode](CellStyle &style) {
            style.underline = mode != 0;
            style.doubleUnderline = mode == 2;
        });
    };
    m_underline = control(fontActions, u"下划线"_s, u"underline", [this, underline] {
        underline(m_editor.currentStyle().underline ? 0 : 1);
    }, Button::Icon, true);
    auto *under = ribbon::menu(m_underline, true);
    option(*under, u"单下划线", 1, [underline] { underline(1); });
    option(*under, u"双下划线", 2, [underline] { underline(2); });
    option(*under, u"取消下划线", 0, [underline] { underline(0); });
    checkedOptions(*under, [this] {
        const auto style = m_editor.currentStyle();
        return style.doubleUnderline ? 2 : style.underline ? 1 : 0;
    });

    auto *border = control(fontActions, u"边框"_s, u"border");
    configureBorderMenu(*border, m_editor);

    for (bool fill : {true, false}) {
        const auto name = fill ? u"填充颜色"_s : u"字体颜色"_s;
        const QStringView artwork = fill ? u"charShading" : u"fontColor";
        auto *button = control(fontActions, name, artwork);
        configureColorButton(*button, artwork, QColor(fill ? u"#ffff00"_s : u"#c00000"_s),
                             fill ? u"无填充"_s : u"自动颜色"_s, [this, fill] {
            const auto style = m_editor.currentStyle();
            return fill ? style.background : style.foreground;
        }, [this, fill, name](QColor value) {
            m_editor.format(name, [&](CellStyle &style) { (fill ? style.background : style.foreground) = value; });
            m_editor.focusGrid();
        });
    }

    auto *alignment = compactGroup(u"对齐方式"_s);
    auto *vertical = row(alignment);
    auto *horizontal = row(alignment);
    for (const auto &[label, art, mode] : {std::tuple{u"顶端对齐", u"valignTop", Qt::AlignTop},
            {u"垂直居中", u"valignMiddle", Qt::AlignVCenter}, {u"底端对齐", u"valignBottom", Qt::AlignBottom},
            {u"左对齐", u"alignLeft", Qt::AlignLeft}, {u"居中", u"alignCenter", Qt::AlignHCenter},
            {u"右对齐", u"alignRight", Qt::AlignRight}}) {
        const bool isVertical = Qt::Alignment(mode).testAnyFlags(Qt::AlignVertical_Mask);
        auto *button = control(isVertical ? vertical : horizontal, QString(label), art, {}, Button::Icon, true);
        m_alignment.insert(mode, button);
        connect(button, &QToolButton::clicked, this, [=, this] {
            m_editor.format(QString(label), [=](CellStyle &style) { (isVertical ? style.vertical : style.horizontal) = mode; });
            syncSelection();
        });
    }
    auto *rotation = ribbon::menu(control(vertical, u"文字方向"_s, u"textDirection"));
    for (const auto &[label, angle] : {std::pair{u"横排文字", 0}, {u"逆时针旋转 45°", 45}, {u"顺时针旋转 45°", -45},
                                          {u"向上旋转 90°", 90}, {u"向下旋转 90°", -90}, {u"竖排文字", 255}}) {
        option(*rotation, label, angle, [this, angle] {
            m_editor.format(u"文字方向"_s, [angle](CellStyle &style) { style.rotation = angle; });
        });
    }
    checkedOptions(*rotation, [this] { return m_editor.currentStyle().rotation; });
    m_wrap = control(vertical, u"自动换行"_s, u"wrap", {}, Button::Text, true);
    connect(m_wrap, &QToolButton::clicked, this, [this](bool enabled) {
        m_editor.format(u"自动换行"_s, [enabled](CellStyle &style) { style.wrap = enabled; });
    });
    for (int amount : {-1, 1}) {
        control(horizontal, amount > 0 ? u"增加缩进"_s : u"减少缩进"_s, amount > 0 ? u"indentMore" : u"indentLess",
            [this, amount] { m_editor.format(u"设置缩进"_s, [amount](CellStyle &style) {
                style.indent = qBound(0, style.indent + amount, 15);
                if (!style.horizontal)
                    style.horizontal = Qt::AlignLeft;
            }); });
    }
    auto *merge = ribbon::menu(control(horizontal, u"合并后居中"_s, u"merge",
        [this] { m_editor.mergeCells(true, false); }, Button::Text), true);
    merge->addAction(u"合并后居中"_s, this, [this] { m_editor.mergeCells(true, false); });
    merge->addAction(u"跨列合并"_s, this, [this] { m_editor.mergeCells(false, true); });
    merge->addAction(u"合并单元格"_s, &m_editor, &Editor::mergeSelection);
    merge->addAction(u"取消合并单元格"_s, &m_editor, &Editor::unmergeSelection);

    auto *numbers = compactGroup(u"数字"_s);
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
    for (const auto &[label, code, sample] : {std::tuple{u"常规", u"", 1234.56},
        {u"数值", u"0.00", 1234.56}, {u"货币", u"¥#,##0.00", 1234.56}, {u"会计专用", u"accounting", 1234.56},
        {u"千位分隔", u"#,##0.00", 1234.56}, {u"短日期", u"yyyy/m/d", 45658.0},
        {u"长日期", u"yyyy\"年\"m\"月\"d\"日\"", 45658.0}, {u"时间", u"h:mm:ss", 0.575},
        {u"百分比", u"0.00%", 0.1567}, {u"分数", u"# ?/?", 1.25},
        {u"科学记数", u"0.00E+00", 1234.56}, {u"文本", u"@", 1234.56}}) {
        const auto entry = code == QStringView(u"accounting") ? accounting(u"¥") : QString(code);
        m_format->addItem(QString(label), entry);
        m_format->setItemData(m_format->count() - 1, sample, ExampleRole);
    }
    m_format->addItem(u"更多数字格式…"_s);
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
    auto *currencies = ribbon::menu(control(numeric, u"会计数字格式"_s, u"currency",
        [applyNumber] { applyNumber(accounting(u"¥")); }), true);
    for (const auto &[label, code] : {std::pair{u"人民币 ¥", u"¥"}, {u"美元 $", u"$"}, {u"欧元 €", u"€"}})
        currencies->addAction(QString(label), this, [applyNumber, code] { applyNumber(accounting(code)); });
    control(numeric, u"百分比样式"_s, u"percent", [applyNumber] { applyNumber(u"0.00%"_s); });
    control(numeric, u"千位分隔样式"_s, u"comma", [applyNumber] { applyNumber(u"#,##0.00"_s); });
    for (int amount : {1, -1}) {
        control(numeric, amount > 0 ? u"增加小数位数"_s : u"减少小数位数"_s, amount > 0 ? u"decMore" : u"decLess",
            [this, amount] { m_editor.format(u"设置小数位数"_s, [amount](CellStyle &style) {
                style.numberFormat = adjustedDecimals(style.numberFormat, amount);
            }); });
    }

    auto *styles = compactGroup(u"样式"_s);
    styles->setSpacing(2);
    const auto styleMenu = [&](const QString &label, QStringView artwork) {
        auto *button = control(styles, label, artwork, {}, Button::Text);
        button->setProperty("ribbonCompactMenu", true);
        button->setIconSize(QSize(16, 16));
        button->setFixedHeight(22);
        button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
        auto *popup = ribbon::menu(button);
        button->setMinimumWidth(0);
        return popup;
    };
    auto *conditional = styleMenu(u"条件格式"_s, u"conditionalFormat");
    using Kind = ConditionalFormat::Kind;
    for (const auto &[label, kind] : {std::pair{u"大于…", Kind::Greater}, {u"小于…", Kind::Less},
        {u"介于…", Kind::Between}, {u"等于…", Kind::Equal}, {u"文本包含…", Kind::Text},
        {u"重复值", Kind::Duplicate}, {u"红黄绿色阶", Kind::ColorScale}}) {
        conditional->addAction(QString(label), this, [this, kind] { m_editor.condition(kind); });
    }
    conditional->addSeparator();
    conditional->addAction(u"清除选区规则"_s, this, [this] { m_editor.clearConditions(false); });
    conditional->addAction(u"清除整张表的规则"_s, this, [this] { m_editor.clearConditions(true); });
    auto *tables = styleMenu(u"套用表格格式"_s, u"tableFormat");
    for (const auto &[label, theme] : {std::pair{u"绿色条纹表格", u"TableStyleMedium4"},
            {u"蓝色条纹表格", u"TableStyleMedium2"}, {u"紫色条纹表格", u"TableStyleMedium5"}}) {
        const auto color = tableColors(theme).first;
        tables->addAction(swatch(color), QString(label), this, [this, theme] { m_editor.tableStyle(QString(theme)); });
    }
    auto *presets = styleMenu(u"单元格样式"_s, u"cellFormat");
    presets->addAction(u"常规"_s, this, [this] { m_editor.clear(Editor::ClearMode::Formats); });
    for (const auto &[label, background, foreground] : {std::tuple{u"好", u"#dff2e4", u"#176344"},
            {u"适中", u"#fbefca", u"#764e12"}, {u"差", u"#fce0e4", u"#992037"}}) {
        const QColor fill{QString(background)};
        const QColor color{QString(foreground)};
        presets->addAction(swatch(fill), QString(label), this, [this, fill, color] {
            m_editor.format(u"应用单元格样式"_s, [=](CellStyle &style) { style.background = fill; style.foreground = color; });
        });
    }

    auto *cells = row(compactGroup(u"单元格"_s));
    auto *insert = combo(cells, u"插入"_s, u"insertCells"_s);
    insert->addAction(u"插入工作表行"_s, this, [this] { m_editor.changeAxis(true, true); });
    insert->addAction(u"插入工作表列"_s, this, [this] { m_editor.changeAxis(false, true); });
    insert->addAction(u"插入工作表"_s, &m_editor, &Editor::addSheet);
    insert->addAction(icon(u"appendRow"), u"在下方追加行"_s, &m_editor, &Editor::appendRows);
    auto *remove = combo(cells, u"删除"_s, u"deleteCells"_s);
    remove->addAction(u"删除工作表行"_s, this, [this] { m_editor.changeAxis(true, false); });
    remove->addAction(u"删除工作表列"_s, this, [this] { m_editor.changeAxis(false, false); });
    remove->addAction(u"删除工作表"_s, &m_editor, &Editor::deleteSheet);
    auto *size = combo(cells, u"格式"_s, u"cellFormat"_s);
    size->addAction(u"单元格大小"_s)->setEnabled(false);
    size->addAction(u"行高…"_s, this, [this] { m_editor.dimensionSize(true, false); });
    size->addAction(u"自动调整行高"_s, this, [this] { m_editor.dimensionSize(true, true); });
    size->addAction(u"列宽…"_s, this, [this] { m_editor.dimensionSize(false, false); });
    size->addAction(u"自动调整列宽"_s, this, [this] { m_editor.dimensionSize(false, true); });
    size->addSeparator();
    size->addAction(u"可见性"_s)->setEnabled(false);
    auto *visibility = size->addMenu(u"隐藏与取消隐藏"_s);
    visibility->addAction(u"隐藏行"_s, this, [this] { m_editor.hideAxis(true, true); });
    visibility->addAction(u"取消隐藏行"_s, this, [this] { m_editor.hideAxis(true, false); });
    visibility->addAction(u"隐藏列"_s, this, [this] { m_editor.hideAxis(false, true); });
    visibility->addAction(u"取消隐藏列"_s, this, [this] { m_editor.hideAxis(false, false); });
    visibility->addAction(u"隐藏工作表"_s, &m_editor, &Editor::hideSheet);
    visibility->addAction(u"取消隐藏工作表…"_s, &m_editor, &Editor::unhideSheet);
    size->addSeparator();
    size->addAction(u"工作表"_s)->setEnabled(false);
    size->addAction(u"重命名工作表…"_s, &m_editor, &Editor::renameSheet);
    size->addAction(icon(u"freeze"), u"冻结或取消冻结窗格"_s, &m_editor, &Editor::toggleFreeze);
    size->addSeparator();
    size->addAction(icon(u"cellFormat"), u"设置单元格格式…"_s, &m_editor, &Editor::formatCellsDialog);

    auto *editing = row(compactGroup(u"编辑"_s));
    auto *quick = new QVBoxLayout;
    quick->setSpacing(1);
    editing->addLayout(quick);
    auto *sum = ribbon::menu(control(quick, u"自动求和"_s, u"sigma", [this] { m_editor.autoSum(u"SUM"_s); }, Button::Text), true);
    for (const auto &[label, function] : {std::pair{u"求和", u"SUM"}, {u"平均值", u"AVERAGE"}, {u"计数", u"COUNT"},
            {u"最大值", u"MAX"}, {u"最小值", u"MIN"}}) {
        sum->addAction(QString(label), this, [this, function] { m_editor.autoSum(QString(function)); });
    }
    auto *fill = ribbon::menu(control(quick, u"填充"_s, u"fillDown", {}, Button::Text));
    using Fill = Editor::FillDirection;
    for (const auto &[label, mode] : {std::pair{u"向下填充", Fill::Down}, {u"向右填充", Fill::Right},
                                      {u"向上填充", Fill::Up}, {u"向左填充", Fill::Left}, {u"填充序列", Fill::Series}})
        fill->addAction(QString(label), this, [this, mode] { m_editor.fill(mode); });
    auto *clear = ribbon::menu(control(quick, u"清除"_s, u"clear", {}, Button::Text));
    using Clear = Editor::ClearMode;
    for (const auto &[label, mode] : {std::pair{u"清除全部", Clear::All}, {u"清除格式", Clear::Formats},
                                      {u"清除内容", Clear::Contents}, {u"清除批注和注释", Clear::Notes}})
        clear->addAction(mode == Clear::Notes ? icon(u"deleteComment") : QIcon{}, QString(label), this,
                         [this, mode] { m_editor.clear(mode); });
    auto *sort = combo(editing, u"排序和筛选"_s, u"sortFilter"_s);
    sort->addAction(u"升序"_s, this, [this] { m_editor.sortSelection(false); });
    sort->addAction(u"降序"_s, this, [this] { m_editor.sortSelection(true); });
    sort->addAction(u"筛选…"_s, &m_editor, &Editor::filterSelection);
    sort->addAction(u"清除筛选条件"_s, &m_editor, &Editor::clearFilter);
    sort->addAction(u"取消筛选"_s, &m_editor, &Editor::removeFilter);
    sort->addAction(u"重新应用"_s, &m_editor, &Editor::recalculate);
    auto *find = ribbon::menu(control(editing, u"查找和选择"_s, u"find", {}, Button::Large, false, false));
    find->addAction(icon(u"find"), u"查找…"_s, this, [this] { m_editor.findReplace(false); });
    find->addAction(icon(u"replace"), u"替换…"_s, this, [this] { m_editor.findReplace(true); });
    find->addAction(u"定位到单元格…"_s, &m_editor, &Editor::goToDialog);
    find->addAction(u"选择公式"_s, this, [this] { m_editor.selectKind(Editor::SelectKind::Formulas); });
    find->addAction(u"选择常量"_s, this, [this] { m_editor.selectKind(Editor::SelectKind::Constants); });
    find->addAction(u"选择空值"_s, this, [this] { m_editor.selectKind(Editor::SelectKind::Blanks); });
    auto *addons = ribbon::menu(control(row(group(page, u"加载项"_s)), u"内置加载项"_s, u"addIns",
                                      {}, Button::Large, false, false));
    addons->addAction(u"清理选区文本空格"_s, &m_editor, &Editor::trimSelection);
    addons->addAction(u"查看当前公式的引用"_s, &m_editor, &Editor::showReferences);
}

}
