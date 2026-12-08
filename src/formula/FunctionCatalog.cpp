#include "formula/FunctionCatalog.h"
#include "ui/UiLanguage.h"

#include <algorithm>
#include <array>

namespace hump {
namespace {

using Category = FunctionCategory;

constexpr FunctionInfo Functions[] = {
    {Category::Finance, u"PMT", u"计算每期付款额", u"利率, 期数, 现值, [终值], [付款时点]", 3},
    {Category::Finance, u"PV", u"计算现值", u"利率, 期数, 每期付款额, [终值], [付款时点]", 3},
    {Category::Finance, u"FV", u"计算终值", u"利率, 期数, 每期付款额, [现值], [付款时点]", 3},
    {Category::Logic, u"IF", u"根据条件返回不同结果", u"条件, 条件为真时的值, [条件为假时的值]", 2},
    {Category::Logic, u"IFERROR", u"公式出错时返回替代值", u"值, 错误时的值", 2},
    {Category::Logic, u"AND", u"所有条件均为真时返回 TRUE", u"条件1, [条件2], …", 1, true},
    {Category::Logic, u"OR", u"任一条件为真时返回 TRUE", u"条件1, [条件2], …", 1, true},
    {Category::Logic, u"NOT", u"反转逻辑值", u"逻辑值", 1},
    {Category::Logic, u"TRUE", u"返回逻辑值 TRUE", {}, 0},
    {Category::Logic, u"FALSE", u"返回逻辑值 FALSE", {}, 0},
    {Category::Text, u"CONCAT", u"连接文本和区域中的值", u"文本1, [文本2], …", 1, true},
    {Category::Text, u"CONCATENATE", u"连接文本", u"文本1, [文本2], …", 1},
    {Category::Text, u"LEFT", u"提取左侧字符", u"文本, [字符数]", 1},
    {Category::Text, u"RIGHT", u"提取右侧字符", u"文本, [字符数]", 1},
    {Category::Text, u"LEN", u"计算字符数", u"文本", 1},
    {Category::Text, u"UPPER", u"转换为大写", u"文本", 1},
    {Category::Text, u"LOWER", u"转换为小写", u"文本", 1},
    {Category::Date, u"DATE", u"按年、月、日生成日期", u"年, 月, 日", 3},
    {Category::Date, u"TODAY", u"返回今天的日期", {}, 0},
    {Category::Date, u"YEAR", u"返回日期的年份", u"日期", 1},
    {Category::Date, u"MONTH", u"返回日期的月份", u"日期", 1},
    {Category::Date, u"DAY", u"返回日期的日", u"日期", 1},
    {Category::Lookup, u"INDEX", u"按行号和列号取值", u"区域, 行号, [列号]", 2},
    {Category::Lookup, u"MATCH", u"查找值在一行或一列中的位置", u"查找值, 查找区域, [匹配类型]", 2},
    {Category::Lookup, u"VLOOKUP", u"在首列查找并返回同一行的值", u"查找值, 区域, 返回列号, [近似匹配]", 3},
    {Category::Math, u"SUM", u"计算总和", u"数值1, [数值2], …", 1, true},
    {Category::Math, u"ROUND", u"四舍五入到指定位数", u"数值, 位数", 2},
    {Category::Math, u"ABS", u"计算绝对值", u"数值", 1},
    {Category::Math, u"INT", u"向下取整", u"数值", 1},
    {Category::Math, u"SQRT", u"计算平方根", u"数值", 1},
    {Category::Statistics, u"AVERAGE", u"计算平均值", u"数值1, [数值2], …", 1, true},
    {Category::Statistics, u"COUNT", u"计算数字个数", u"值1, [值2], …", 1, true},
    {Category::Statistics, u"COUNTA", u"计算非空值个数", u"值1, [值2], …", 1, true},
    {Category::Statistics, u"MAX", u"返回最大值", u"数值1, [数值2], …", 1, true},
    {Category::Statistics, u"MIN", u"返回最小值", u"数值1, [数值2], …", 1, true},
};

}

std::span<const FunctionInfo> functionCatalog()
{
    if (uiLanguage() == UiLanguage::SimplifiedChinese)
        return Functions;
    static const auto english = [] {
        auto functions = std::to_array(Functions);
        for (auto &function : functions) {
            function.description = uiTextView(function.description);
            function.parameters = uiTextView(function.parameters);
        }
        return functions;
    }();
    return english;
}

const FunctionInfo *functionInfo(QStringView name)
{
    const auto items = functionCatalog();
    const auto found = std::ranges::find_if(items, [name](const FunctionInfo &item) {
        return name.compare(item.name, Qt::CaseInsensitive) == 0;
    });
    return found == items.end() ? nullptr : &*found;
}

QStringView functionCategoryName(FunctionCategory category)
{
    switch (category) {
    case Category::Finance: return uiTextView(u"财务");
    case Category::Logic: return uiTextView(u"逻辑");
    case Category::Text: return uiTextView(u"文本");
    case Category::Date: return uiTextView(u"日期和时间");
    case Category::Lookup: return uiTextView(u"查找和引用");
    case Category::Math: return uiTextView(u"数学和三角函数");
    case Category::Statistics: return uiTextView(u"统计");
    }
    return {};
}

}
