#include "ui/ribbon/Ribbon.h"
#include "ui/UiLanguage.h"
#include "editor/SpreadsheetEditor.h"
#include "model/ChartData.h"
#include "ui/ribbon/RibbonWidgets.h"

#include <QPainter>

using namespace Qt::StringLiterals;

namespace hump {
using namespace ribbon;
namespace {

const QColor DataIconColor(u"#345347"_s);

QIcon sortIcon(bool descending)
{
    QPixmap image(68, 68);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.scale(4, 4);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(DataIconColor, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const auto tip = descending ? 14 : 3;
    const auto shoulders = descending ? 11 : 6;
    painter.drawLine(4, 3, 4, 14);
    painter.drawPolyline(QPolygonF{{1.4, qreal(shoulders)}, {4, qreal(tip)}, {6.6, qreal(shoulders)}});
    for (int line = 0; line < 3; ++line)
        painter.drawLine(9, 4 + line * 4, 12 + (descending ? 2 - line : line) * 2, 4 + line * 4);
    painter.end();
    return QIcon(image);
}

QIcon chartIcon(ChartKind kind)
{
    QPixmap image(72, 72);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.scale(3, 3);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto &color = DataIconColor;
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 1.6));
    if (circularChart(kind)) {
        painter.drawEllipse(QRectF(4, 4, 16, 16));
        if (kind == ChartKind::Doughnut)
            painter.drawEllipse(QRectF(9, 9, 6, 6));
        painter.drawLine(QPointF(12, kind == ChartKind::Pie ? 12 : 9), QPointF(12, 4));
        painter.drawLine(QPointF(kind == ChartKind::Pie ? 12 : 15, 12), QPointF(20, 12));
    } else if (kind == ChartKind::Radar) {
        const QPolygonF border{{12, 3}, {21, 10}, {18, 20}, {6, 20}, {3, 10}};
        painter.drawPolygon(border);
        for (const auto &point : border)
            painter.drawLine(QPointF(12, 12), point);
    } else {
        painter.drawPolyline(QPolygonF{{4, 4}, {4, 20}, {21, 20}});
        if (kind == ChartKind::Column || kind == ChartKind::Bar) {
            painter.setBrush(color);
            painter.setPen(Qt::NoPen);
            for (int index = 0; index < 3; ++index) {
                const auto length = 5 + index * 3;
                painter.drawRect(kind == ChartKind::Column ? QRectF(7 + index * 4.5, 18 - length, 3, length)
                                                          : QRectF(6, 15 - index * 5, length, 3));
            }
        } else {
            const QPolygonF points{{7, 15}, {11, 9}, {15, 13}, {20, 6}};
            if (kind == ChartKind::Scatter) {
                painter.setBrush(color);
                painter.setPen(Qt::NoPen);
                for (const auto &point : points)
                    painter.drawEllipse(point, 1.4, 1.4);
            } else if (kind == ChartKind::Area) {
                auto area = points;
                area << QPointF(20, 18) << QPointF(7, 18);
                painter.setBrush(QColor(u"#d8ebe4"_s));
                painter.drawPolygon(area);
            } else {
                painter.drawPolyline(points);
            }
        }
    }
    painter.end();
    return QIcon(image);
}

}

void Ribbon::buildChartGroup(QHBoxLayout *page)
{
    auto *groupTools = row(group(page, uiText(u"图表"), false));
    auto *insert = tool(groupTools, uiText(u"图表"), uiText(u"根据选区创建图表"),
        [this] { m_editor.insertChart(); }, false, chartIcon(ChartKind::Column), Button::Large);
    m_editControls.append(insert);
    auto *options = menu(insert, true);
    options->addAction(chartIcon(ChartKind::Column), uiText(u"推荐的图表…"), this, [this] { m_editor.insertChart(); });
    options->addSeparator();
    for (const auto kind : ChartKinds) {
        options->addAction(chartIcon(kind), chartKindName(kind).toString(), this,
            [this, kind] { m_editor.insertChart(kind); });
    }
    auto *commands = new QVBoxLayout;
    commands->setSpacing(2);
    groupTools->addLayout(commands);
    m_chartControls.append(tool(commands, uiText(u"编辑图表"), uiText(u"编辑所选图表"),
        [this] { m_editor.editChart(); }, false, u"cellFormat"));
    m_chartControls.append(tool(commands, uiText(u"删除图表"), uiText(u"删除所选图表"),
        [this] { m_editor.deleteChart(); }, false, u"deleteCells"));
}

void Ribbon::buildData(QHBoxLayout *page)
{
    auto *sort = group(page, uiText(u"排序和筛选"), false);
    auto *order = row(sort);
    m_editControls.append(tool(order, uiText(u"升序"), uiText(u"升序排序数据"),
        [this] { m_editor.sortSelection(false); }, false, sortIcon(false), Button::Text));
    m_editControls.append(tool(order, uiText(u"降序"), uiText(u"降序排序数据"),
        [this] { m_editor.sortSelection(true); }, false, sortIcon(true), Button::Text));
    m_editControls.append(tool(order, uiText(u"自定义排序"), uiText(u"按指定列和次序排序"),
        [this] { m_editor.sortDialog(); }, false, u"cellFormat"));
    auto *filters = row(sort);
    m_editControls.append(tool(filters, uiText(u"筛选"), uiText(u"开启或关闭自动筛选"),
        [this] { m_editor.filterSelection(); }, false, u"filter"));
    m_editControls.append(tool(filters, uiText(u"清除筛选条件"), uiText(u"显示所有筛选结果"),
        [this] { m_editor.clearFilter(); }, false, u"clear"));
    m_editControls.append(tool(filters, uiText(u"重新应用"), uiText(u"重新计算并应用筛选"),
        [this] { m_editor.recalculate(); }, false, tintedIcon(u"redo", DataIconColor), Button::Text));

    auto *cleanup = group(page, uiText(u"数据工具"), false);
    auto *duplicates = tool(cleanup, uiText(u"删除重复项"), uiText(u"根据选中的比较列删除重复行"),
        [this] { m_editor.removeDuplicates(); }, false, u"deleteCells");
    duplicates->setMinimumWidth(qMax(112, duplicates->minimumWidth()));
    m_editControls.append(duplicates);
    m_editControls.append(tool(cleanup, uiText(u"清理空格"), uiText(u"清理选区中多余的文本空格"),
        [this] { m_editor.trimSelection(); }, false, u"clear"));

    m_editControls.append(tool(cleanup, uiText(u"分列"), uiText(u"按分隔符拆分文本"),
        [this] { m_editor.splitColumn(); }, false, u"cellFormat"));

    m_editControls.append(tool(cleanup, uiText(u"数据验证"), uiText(u"设置允许输入的内容和提示"),
        [this] { m_editor.dataValidationDialog(); }, false, u"filter"));
    m_editControls.append(tool(cleanup, uiText(u"选择列表值"), uiText(u"从当前单元格的验证列表选择"),
        [this] { m_editor.chooseValidationValue(); }, false, u"cellFormat"));

    buildChartGroup(page);

    auto *links = row(group(page, uiText(u"工作簿链接"), false));
    m_editControls.append(tool(links, uiText(u"插入工作簿引用"), uiText(u"从其他工作簿选择单元格或区域"),
        [this] { m_editor.insertWorkbookReference(); }, false, tintedIcon(u"fileOpen", DataIconColor), Button::Large));
    tool(links, uiText(u"工作簿链接"), uiText(u"刷新、更改或断开工作簿链接"),
        [this] { m_editor.manageWorkbookLinks(); }, false, u"recentFiles", Button::Large);
}

}
