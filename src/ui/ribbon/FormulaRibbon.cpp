#include "ui/ribbon/Ribbon.h"
#include "ui/UiLanguage.h"
#include "ui/ribbon/RibbonWidgets.h"
#include "editor/SpreadsheetEditor.h"
#include "formula/FunctionCatalog.h"

#include <QPainter>

using namespace Qt::StringLiterals;

namespace hump {
using namespace ribbon;
namespace {

QIcon glyphIcon(QStringView glyph, bool book = false)
{
    QPixmap pixels(72, 72);
    pixels.fill(Qt::transparent);
    QPainter painter(&pixels);
    painter.scale(3, 3);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor outline(u"#345347"_s);
    if (book) {
        painter.setPen(QPen(outline, 1.3));
        painter.drawRoundedRect(QRectF(3.6, 2, 16.8, 20), 1.3, 1.3);
        painter.drawLine(QPointF(4, 18.6), QPointF(20, 18.6));
    }
    auto font = painter.font();
    font.setPixelSize(book ? 13 : 20);
    font.setBold(!book);
    if (glyph == u"ƒx") {
        font.setFamily(u"Times New Roman"_s);
        font.setItalic(true);
    }
    painter.setFont(font);
    painter.setPen(outline);
    painter.drawText(book ? QRectF(4, 2, 16, 17) : QRectF(0, 0, 24, 24), Qt::AlignCenter, glyph.toString());
    painter.end();
    return QIcon(pixels);
}

void addFunction(QMenu &target, SpreadsheetEditor &editor, const FunctionInfo &function)
{
    const auto name = function.name.toString();
    auto *action = target.addAction(u"%1　%2"_s.arg(function.name, function.description),
        &editor, [&editor, name] { editor.insertFunction(name); });
    action->setData(name);
    action->setToolTip(u"%1(%2)"_s.arg(function.name, function.parameters));
}

}

void Ribbon::buildFormulas(QHBoxLayout *page)
{
    using Category = FunctionCategory;
    auto *functions = row(group(page, uiText(u"函数库"), false));
    m_editControls.append(tool(functions, uiText(u"插入函数"), uiText(u"搜索并插入函数"),
        [this] { m_editor.chooseFunction(); }, false, glyphIcon(u"ƒx"), Button::Large));

    auto *sum = tool(functions, uiText(u"自动求和"), uiText(u"自动求和"),
        [this] { m_editor.autoSum(u"SUM"_s); }, false, u"sigma", Button::Large);
    m_editControls.append(sum);
    auto *sumMenu = menu(sum, true);
    const std::pair<QStringView, QStringView> quick[] = {
        {uiTextView(u"求和"), u"SUM"}, {uiTextView(u"平均值"), u"AVERAGE"}, {uiTextView(u"计数"), u"COUNT"}, {uiTextView(u"最大值"), u"MAX"}, {uiTextView(u"最小值"), u"MIN"},
    };
    for (const auto &[label, name] : quick)
        sumMenu->addAction(label.toString(), &m_editor, [this, name] { m_editor.autoSum(name.toString()); });
    sumMenu->addSeparator();
    sumMenu->addAction(uiText(u"其他函数…"), &m_editor, &SpreadsheetEditor::chooseFunction);

    auto *recent = tool(functions, uiText(u"最近使用"), uiText(u"最近使用的函数"), {}, false, glyphIcon(u"☆", true), Button::Large);
    m_editControls.append(recent);
    auto *recentMenu = menu(recent);
    connect(recentMenu, &QMenu::aboutToShow, this, [this, recentMenu] {
        recentMenu->clear();
        for (const auto &name : m_editor.recentFunctions()) {
            if (const auto *function = functionInfo(name))
                addFunction(*recentMenu, m_editor, *function);
        }
        if (recentMenu->isEmpty())
            recentMenu->addAction(uiText(u"暂无最近使用的函数"))->setEnabled(false);
    });

    struct CategoryMenu { Category category; QStringView label; QIcon artwork; };
    const CategoryMenu categories[] = {
        {Category::Finance, uiTextView(u"财务"), icon(u"currency")},
        {Category::Logic, uiTextView(u"逻辑"), glyphIcon(u"?", true)},
        {Category::Text, uiTextView(u"文本"), glyphIcon(u"A", true)},
        {Category::Date, uiTextView(u"日期和时间"), icon(u"recentFiles")},
        {Category::Lookup, uiTextView(u"查找和引用"), icon(u"find")},
        {Category::Math, uiTextView(u"数学和三角函数"), glyphIcon(u"√", true)},
        {Category::Statistics, uiTextView(u"其他函数"), glyphIcon(u"⋯", true)},
    };
    for (const auto &category : categories) {
        auto *button = tool(functions, category.label.toString(), functionCategoryName(category.category).toString(),
            {}, false, category.artwork, Button::Large);
        m_editControls.append(button);
        auto *dropdown = menu(button);
        if (category.category == Category::Statistics)
            dropdown->addSection(uiText(u"统计"));
        for (const auto &function : functionCatalog()) {
            if (function.category == category.category)
                addFunction(*dropdown, m_editor, function);
        }
    }

    auto *names = group(page, uiText(u"定义名称"), false);
    tool(names, uiText(u"名称管理器"), uiText(u"查看和管理工作簿及工作表的定义名称"),
        [this] { m_editor.manageNames(); }, false, glyphIcon(u"N", true), Button::Text);
    m_editControls.append(tool(names, uiText(u"新建名称"), uiText(u"为选择的单元格或区域定义名称"),
        [this] { m_editor.defineName(); }, false, glyphIcon(u"+", true), Button::Text));

    auto *audit = row(group(page, uiText(u"公式审核"), false));
    auto *trace = new QVBoxLayout;
    trace->setSpacing(2);
    audit->addLayout(trace);
    auto *precedents = tool(trace, uiText(u"追踪引用单元格"), uiText(u"追踪当前公式直接引用的单元格"),
        [this] { m_editor.traceFormula(false); }, false, glyphIcon(u"↘"), Button::Text);
    auto *dependents = tool(trace, uiText(u"追踪从属单元格"), uiText(u"追踪直接引用当前单元格的公式"),
        [this] { m_editor.traceFormula(true); }, false, glyphIcon(u"↗"), Button::Text);
    precedents->setMinimumWidth(qMax(146, precedents->minimumWidth()));
    dependents->setMinimumWidth(qMax(146, dependents->minimumWidth()));
    tool(trace, uiText(u"删除箭头"), uiText(u"清除公式追踪箭头"),
        [this] { m_editor.clearFormulaTrace(); }, false, u"clear");
    m_formulas = tool(audit, uiText(u"显示公式"), uiText(u"显示公式或计算结果"), {}, true, glyphIcon(u"ƒx", true), Button::Large);
    connect(m_formulas, &QToolButton::clicked, &m_editor, &SpreadsheetEditor::showFormulas);
    tool(audit, uiText(u"错误检查"), uiText(u"检查整个工作簿中的公式错误"),
        [this] { m_editor.checkFormulaErrors(); }, false, glyphIcon(u"!", true), Button::Large);

    auto *calculation = group(page, uiText(u"计算"), false);
    tool(calculation, uiText(u"立即计算"), uiText(u"重新计算整个工作簿"),
        [this] { m_editor.recalculate(); }, false, u"cellFormat");
    tool(calculation, uiText(u"计算工作表"), uiText(u"重新计算当前工作表及其依赖项"),
        [this] { m_editor.recalculateCurrentSheet(); }, false, u"tableFormat");
}

}
