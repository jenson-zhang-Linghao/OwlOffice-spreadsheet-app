#include "ui/ribbon/Ribbon.h"
#include "editor/SpreadsheetEditor.h"
#include "ui/ribbon/RibbonWidgets.h"

#include <QCheckBox>

using namespace Qt::StringLiterals;

namespace hump {
using namespace ribbon;
namespace {

QIcon fitIcon()
{
    QPixmap image(72, 72);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.scale(3, 3);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(u"#345347"_s), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(QPolygonF{{3, 8}, {3, 3}, {8, 3}});
    painter.drawPolyline(QPolygonF{{16, 3}, {21, 3}, {21, 8}});
    painter.drawPolyline(QPolygonF{{21, 16}, {21, 21}, {16, 21}});
    painter.drawPolyline(QPolygonF{{8, 21}, {3, 21}, {3, 16}});
    painter.drawRoundedRect(QRectF(7.5, 7.5, 9, 9), 1, 1);
    painter.end();
    return QIcon(image);
}

}

void Ribbon::buildView(QHBoxLayout *page)
{
    auto *display = row(group(page, u"显示"_s, false));
    display->setSpacing(16);
    auto *sheet = new QVBoxLayout;
    auto *editor = new QVBoxLayout;
    display->addLayout(sheet);
    display->addLayout(editor);
    const auto check = [this](QVBoxLayout *layout, const QString &text, const QString &description, auto slot) {
        auto *box = new QCheckBox(text);
        box->setToolTip(description);
        connect(box, &QCheckBox::clicked, &m_editor, slot);
        layout->addWidget(box);
        return box;
    };
    m_gridLines = check(sheet, u"网格线"_s, u"显示工作表网格线"_s, &SpreadsheetEditor::setGridLines);
    m_headings = check(sheet, u"行列标题"_s, u"显示行号和列名"_s, &SpreadsheetEditor::setHeadings);
    m_formulaBar = check(editor, u"编辑栏"_s, u"显示公式编辑栏和名称框"_s, &SpreadsheetEditor::setFormulaBarVisible);
    m_viewFormulas = check(editor, u"显示公式"_s, u"直接在单元格中显示公式"_s, &SpreadsheetEditor::showFormulas);
    m_editControls.append(m_gridLines);
    m_editControls.append(m_headings);

    auto *zoom = row(group(page, u"缩放"_s, false));
    tool(zoom, u"缩放"_s, u"选择预设比例或输入自定义比例"_s,
        [this] { m_editor.zoomDialog(); }, false, u"find", Button::Large);
    tool(zoom, u"100%"_s, u"恢复到 100% 缩放比例"_s,
        [this] { m_editor.setZoom(100); }, false, u"percent", Button::Large);
    auto *fit = tool(zoom, u"缩放到选区"_s, u"将所选区域显示在窗口内"_s,
        [this] { m_editor.zoomToSelection(); }, false, fitIcon(), Button::Large);
    fit->setMinimumWidth(100);

    auto *window = row(group(page, u"窗口"_s, false));
    auto *freeze = tool(window, u"冻结窗格"_s, u"保持指定行或列可见"_s, {}, false, u"freeze", Button::Large);
    freeze->setMinimumWidth(92);
    m_editControls.append(freeze);
    auto *choices = menu(freeze);
    m_freezeAction = choices->addAction(icon(u"freeze"), u"冻结窗格"_s, &m_editor, &SpreadsheetEditor::toggleFreeze);
    choices->addSeparator();
    choices->addAction(icon(u"valignTop"), u"冻结首行"_s, this, [this] { m_editor.setFrozenPanes({1, 0}); });
    choices->addAction(icon(u"alignLeft"), u"冻结首列"_s, this, [this] { m_editor.setFrozenPanes({0, 1}); });
}

void Ribbon::syncView()
{
    const auto &book = m_editor.workbook();
    const auto &sheet = book.sheets.at(book.active);
    m_gridLines->setChecked(sheet.gridLines);
    m_headings->setChecked(sheet.headings);
    m_formulaBar->setChecked(m_editor.formulaBarVisible());
    m_viewFormulas->setChecked(sheet.showFormulas);
    m_freezeAction->setText(sheet.freeze == Address{0, 0} ? u"冻结窗格"_s : u"取消冻结窗格"_s);
}

}
