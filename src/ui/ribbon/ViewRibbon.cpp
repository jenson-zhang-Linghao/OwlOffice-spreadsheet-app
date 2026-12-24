#include "ui/ribbon/Ribbon.h"
#include "ui/UiLanguage.h"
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
    auto *display = row(group(page, uiText(u"显示"), false));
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
    m_gridLines = check(sheet, uiText(u"网格线"), uiText(u"显示工作表网格线"), &SpreadsheetEditor::setGridLines);
    m_headings = check(sheet, uiText(u"行列标题"), uiText(u"显示行号和列名"), &SpreadsheetEditor::setHeadings);
    m_formulaBar = check(editor, uiText(u"编辑栏"), uiText(u"显示公式编辑栏和名称框"), &SpreadsheetEditor::setFormulaBarVisible);
    m_viewFormulas = check(editor, uiText(u"显示公式"), uiText(u"直接在单元格中显示公式"), &SpreadsheetEditor::showFormulas);
    m_editControls.append(m_gridLines);
    m_editControls.append(m_headings);

    auto *zoom = row(group(page, uiText(u"缩放"), false));
    tool(zoom, uiText(u"缩放"), uiText(u"选择预设比例或输入自定义比例"),
        [this] { m_editor.zoomDialog(); }, false, u"find", Button::Large);
    tool(zoom, u"100%"_s, uiText(u"恢复到 100% 缩放比例"),
        [this] { m_editor.setZoom(100); }, false, u"percent", Button::Large);
    auto *fit = tool(zoom, uiText(u"缩放到选区"), uiText(u"将所选区域显示在窗口内"),
        [this] { m_editor.zoomToSelection(); }, false, fitIcon(), Button::Large);
    fit->setMinimumWidth(qMax(100, fit->minimumWidth()));

    auto *window = row(group(page, uiText(u"窗口"), false));
    auto *freeze = tool(window, uiText(u"冻结窗格"), uiText(u"保持指定行或列可见"), {}, false, u"freeze", Button::Large);
    freeze->setMinimumWidth(qMax(92, freeze->minimumWidth()));
    m_editControls.append(freeze);
    auto *choices = menu(freeze);
    m_freezeAction = choices->addAction(icon(u"freeze"), uiText(u"冻结窗格"), &m_editor, &SpreadsheetEditor::toggleFreeze);
    choices->addSeparator();
    choices->addAction(icon(u"valignTop"), uiText(u"冻结首行"), this, [this] { m_editor.setFrozenPanes({1, 0}); });
    choices->addAction(icon(u"alignLeft"), uiText(u"冻结首列"), this, [this] { m_editor.setFrozenPanes({0, 1}); });
    auto *printing = group(page, uiText(u"打印区域"), false);
    m_editControls.append(tool(printing, uiText(u"页面设置…"), uiText(u"设置打印区域、标题、纸张和分页"),
        [this] { m_editor.editPrintSetup(); }, false, u"cellFormat"));
    tool(printing, uiText(u"打印预览…"), uiText(u"查看分页并打印当前工作表"),
        [this] { m_editor.showPrintPreview(); }, false, u"find");

}

void Ribbon::syncView()
{
    const auto &book = m_editor.workbook();
    const auto &sheet = book.sheets.at(book.active);
    m_gridLines->setChecked(sheet.gridLines);
    m_headings->setChecked(sheet.headings);
    m_formulaBar->setChecked(m_editor.formulaBarVisible());
    m_viewFormulas->setChecked(sheet.showFormulas);
    m_freezeAction->setText(sheet.freeze == Address{0, 0} ? uiText(u"冻结窗格") : uiText(u"取消冻结窗格"));
}

}
