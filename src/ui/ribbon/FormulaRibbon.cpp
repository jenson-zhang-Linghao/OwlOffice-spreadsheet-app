#include "ui/ribbon/Ribbon.h"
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
    auto *functions = row(group(page, u"函数库"_s, false));
    m_editControls.append(tool(functions, u"插入函数"_s, u"搜索并插入函数"_s,
        [this] { m_editor.chooseFunction(); }, false, glyphIcon(u"ƒx"), Button::Large));

    auto *sum = tool(functions, u"自动求和"_s, u"自动求和"_s,
        [this] { m_editor.autoSum(u"SUM"_s); }, false, u"sigma", Button::Large);
    m_editControls.append(sum);
    auto *sumMenu = menu(sum, true);
    constexpr std::pair<QStringView, QStringView> quick[] = {
        {u"求和", u"SUM"}, {u"平均值", u"AVERAGE"}, {u"计数", u"COUNT"}, {u"最大值", u"MAX"}, {u"最小值", u"MIN"},
    };
    for (const auto &[label, name] : quick)
        sumMenu->addAction(label.toString(), &m_editor, [this, name] { m_editor.autoSum(name.toString()); });
    sumMenu->addSeparator();
    sumMenu->addAction(u"其他函数…"_s, &m_editor, &SpreadsheetEditor::chooseFunction);

    auto *recent = tool(functions, u"最近使用"_s, u"最近使用的函数"_s, {}, false, glyphIcon(u"☆", true), Button::Large);
    m_editControls.append(recent);
    auto *recentMenu = menu(recent);
    connect(recentMenu, &QMenu::aboutToShow, this, [this, recentMenu] {
        recentMenu->clear();
        for (const auto &name : m_editor.recentFunctions()) {
            if (const auto *function = functionInfo(name))
                addFunction(*recentMenu, m_editor, *function);
        }
        if (recentMenu->isEmpty())
            recentMenu->addAction(u"暂无最近使用的函数"_s)->setEnabled(false);
    });

    struct CategoryMenu { Category category; QStringView label; QIcon artwork; };
    const CategoryMenu categories[] = {
        {Category::Finance, u"财务", icon(u"currency")},
        {Category::Logic, u"逻辑", glyphIcon(u"?", true)},
        {Category::Text, u"文本", glyphIcon(u"A", true)},
        {Category::Date, u"日期和时间", icon(u"recentFiles")},
        {Category::Lookup, u"查找和引用", icon(u"find")},
        {Category::Math, u"数学和三角函数", glyphIcon(u"√", true)},
        {Category::Statistics, u"其他函数", glyphIcon(u"⋯", true)},
    };
    for (const auto &category : categories) {
        auto *button = tool(functions, category.label.toString(), functionCategoryName(category.category).toString(),
            {}, false, category.artwork, Button::Large);
        m_editControls.append(button);
        auto *dropdown = menu(button);
        if (category.category == Category::Statistics)
            dropdown->addSection(u"统计"_s);
        for (const auto &function : functionCatalog()) {
            if (function.category == category.category)
                addFunction(*dropdown, m_editor, function);
        }
    }

    auto *audit = row(group(page, u"公式审核"_s, false));
    auto *trace = new QVBoxLayout;
    trace->setSpacing(2);
    audit->addLayout(trace);
    auto *precedents = tool(trace, u"追踪引用单元格"_s, u"追踪当前公式直接引用的单元格"_s,
        [this] { m_editor.traceFormula(false); }, false, glyphIcon(u"↘"), Button::Text);
    auto *dependents = tool(trace, u"追踪从属单元格"_s, u"追踪直接引用当前单元格的公式"_s,
        [this] { m_editor.traceFormula(true); }, false, glyphIcon(u"↗"), Button::Text);
    precedents->setMinimumWidth(146);
    dependents->setMinimumWidth(146);
    tool(trace, u"删除箭头"_s, u"清除公式追踪箭头"_s,
        [this] { m_editor.clearFormulaTrace(); }, false, u"clear");
    m_formulas = tool(audit, u"显示公式"_s, u"显示公式或计算结果"_s, {}, true, glyphIcon(u"ƒx", true), Button::Large);
    connect(m_formulas, &QToolButton::clicked, &m_editor, &SpreadsheetEditor::showFormulas);
    tool(audit, u"错误检查"_s, u"检查当前工作表中的公式错误"_s,
        [this] { m_editor.checkFormulaErrors(); }, false, glyphIcon(u"!", true), Button::Large);

    auto *calculation = group(page, u"计算"_s, false);
    tool(calculation, u"立即计算"_s, u"重新计算整个工作簿"_s,
        [this] { m_editor.recalculate(); }, false, u"cellFormat");
    tool(calculation, u"计算工作表"_s, u"重新计算当前工作表及其依赖项"_s,
        [this] { m_editor.recalculateCurrentSheet(); }, false, u"tableFormat");
}

}
