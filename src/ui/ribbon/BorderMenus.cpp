#include "ui/ribbon/BorderMenus.h"
#include "ui/UiLanguage.h"
#include "ui/ribbon/ColorMenus.h"
#include "ui/ribbon/RibbonWidgets.h"
#include "editor/BorderPen.h"
#include "editor/SpreadsheetEditor.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QPainter>
#include <initializer_list>
#include <memory>

using namespace Qt::StringLiterals;

namespace hump::ribbon {
namespace {

using Editor = SpreadsheetEditor;
using Mode = Editor::BorderMode;
using Tool = Editor::BorderTool;

struct Preset
{
    QStringView label;
    Mode mode;
    QStringView primary;
    QStringView bottom;
};

constexpr std::initializer_list<Preset> PresetGroups[] = {
    {{u"下框线", Mode::Bottom, {}, {}}, {u"上框线", Mode::Top, {}, {}},
     {u"左框线", Mode::Left, {}, {}}, {u"右框线", Mode::Right, {}, {}}},
    {{u"无框线", Mode::None, {}, {}}, {u"所有框线", Mode::All, {}, {}}, {u"外侧框线", Mode::Outside, {}, {}},
     {u"内部框线", Mode::Inside, {}, {}}, {u"粗外框线", Mode::Outside, u"thick", {}}},
    {{u"双底框线", Mode::Bottom, u"double", {}}, {u"粗底框线", Mode::Bottom, u"thick", {}},
     {u"上下框线", Mode::TopBottom, {}, {}}, {u"上框线和粗下框线", Mode::TopBottom, u"thin", u"thick"},
     {u"上框线和双下框线", Mode::TopBottom, u"thin", u"double"}}
};

constexpr std::pair<QStringView, QStringView> BorderLines[]{
    {u"thin", u"细实线"}, {u"medium", u"中实线"}, {u"thick", u"粗实线"}, {u"double", u"双线"},
    {u"hair", u"极细线"}, {u"dotted", u"点线"}, {u"dashed", u"虚线"}, {u"mediumDashed", u"中虚线"},
    {u"dashDot", u"点划线"}, {u"mediumDashDot", u"中点划线"}, {u"dashDotDot", u"双点划线"},
    {u"mediumDashDotDot", u"中双点划线"}, {u"slantDashDot", u"斜点划线"}
};

const QColor Ink(u"#245d50"_s);

QIcon drawIcon(QSize size, const auto &draw)
{
    QIcon icon;
    for (int scale : {1, 2}) {
        QPixmap pixels(size * scale);
        pixels.setDevicePixelRatio(scale);
        pixels.fill(Qt::transparent);
        QPainter painter(&pixels);
        painter.setRenderHint(QPainter::Antialiasing);
        draw(painter);
        painter.end();
        icon.addPixmap(pixels);
    }
    return icon;
}

QIcon presetIcon(const Preset &preset)
{
    return drawIcon({18, 18}, [&](QPainter &painter) {
        const QRectF outline(3, 3, 12, 12);
        const QLineF middleAcross(3, 9, 15, 9);
        const QLineF middleDown(9, 3, 9, 15);
        if (preset.mode != Mode::All) {
            QPen guide(QColor(u"#91b4a8"_s), 0.8, Qt::DotLine, Qt::FlatCap);
            painter.setPen(guide);
            painter.drawRect(outline);
            painter.drawLine(middleAcross);
            painter.drawLine(middleDown);
        }
        painter.setPen(QPen(Ink, preset.primary == u"thick" ? 2.5 : 1.25, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        if (preset.mode == Mode::All || preset.mode == Mode::Outside)
            painter.drawRect(outline);
        if (preset.mode == Mode::All || preset.mode == Mode::Inside) {
            painter.drawLine(middleAcross);
            painter.drawLine(middleDown);
        }
        if (preset.mode == Mode::Top || preset.mode == Mode::TopBottom)
            painter.drawLine(outline.topLeft(), outline.topRight());
        if (preset.mode == Mode::Left)
            painter.drawLine(outline.topLeft(), outline.bottomLeft());
        if (preset.mode == Mode::Right)
            painter.drawLine(outline.topRight(), outline.bottomRight());
        if (preset.mode == Mode::Bottom || preset.mode == Mode::TopBottom) {
            const auto bottom = preset.bottom.isEmpty() ? preset.primary : preset.bottom;
            painter.setPen(QPen(Ink, bottom == u"thick" ? 2.6 : bottom == u"double" ? 0.9 : 1.25, Qt::SolidLine, Qt::FlatCap));
            if (bottom == u"double") {
                painter.drawLine(QLineF(3, 13.8, 15, 13.8));
                painter.drawLine(QLineF(3, 15.5, 15, 15.5));
            } else {
                painter.drawLine(outline.bottomLeft(), outline.bottomRight());
            }
        }
    });
}

QIcon toolIcon(Tool tool)
{
    return drawIcon({18, 18}, [tool](QPainter &painter) {
        painter.setPen(QPen(Ink, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (tool == Tool::Erase) {
            painter.drawPolygon(QPolygonF{{3, 11}, {10, 3}, {15, 7.5}, {8, 15}, {6, 15}});
            painter.drawLine(QLineF(5, 8.8, 10, 12.8));
            painter.drawLine(QLineF(8.5, 15, 15, 15));
            return;
        }
        painter.drawPolyline(QPolygonF{{10.5, 3.5}, {3, 3.5}, {3, 15}, {14.5, 15}, {14.5, 9}});
        if (tool == Tool::Grid) {
            painter.drawLine(QLineF(3, 9, 6.7, 9));
            painter.drawLine(QLineF(8, 3.5, 8, 7.4));
            painter.drawLine(QLineF(8, 13, 8, 15));
        }
        painter.drawPolygon(QPolygonF{{7.7, 9.8}, {13.8, 3.2}, {15.7, 5}, {9.5, 11.5}, {7, 12.5}});
        painter.drawLine(QLineF(7.7, 9.8, 9.5, 11.5));
    });
}

QIcon lineIcon(QStringView kind)
{
    return drawIcon({30, 16}, [kind](QPainter &painter) {
        painter.setPen(borderPen({kind.toString(), QColor(u"#5a625f"_s)}));
        if (kind == u"double") {
            painter.drawLine(QLineF(1, 6.5, 29, 6.5));
            painter.drawLine(QLineF(1, 9.5, 29, 9.5));
        } else {
            painter.drawLine(QLineF(1, 8, 29, 8));
        }
    });
}

QIcon colorIcon(QColor color)
{
    return drawIcon({18, 18}, [color](QPainter &painter) {
        painter.setPen(QColor(u"#9eb1a5"_s));
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(1.5, 4, 15, 10), 1.2, 1.2);
    });
}

void moreBorders(QWidget *parent, Editor &editor, Border current)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText(u"更多边框"));
    auto *layout = new QFormLayout(&dialog);
    auto *line = new QComboBox(&dialog);
    line->setIconSize(QSize(30, 16));
    for (const auto &[code, label] : BorderLines)
        line->addItem(lineIcon(code), uiText(label), code.toString());
    line->setCurrentIndex(qMax(0, line->findData(current.line)));
    layout->addRow(uiText(u"线型"), line);
    auto *color = new QToolButton(&dialog);
    color->setText(uiText(u"选择颜色"));
    color->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    color->setIcon(colorIcon(current.color));
    populateColors(*menu(color), {}, [&current] { return current.color; }, [&current, color](QColor chosen) {
        current.color = chosen;
        color->setIcon(colorIcon(chosen));
    });
    layout->addRow(uiText(u"线条颜色"), color);
    auto *sides = new QGridLayout;
    QList<QCheckBox *> boxes;
    for (const auto name : {uiTextView(u"上框线"), uiTextView(u"右框线"), uiTextView(u"下框线"), uiTextView(u"左框线"),
                            uiTextView(u"内部横线"), uiTextView(u"内部竖线"), uiTextView(u"向下对角线"), uiTextView(u"向上对角线")}) {
        auto *box = new QCheckBox(name.toString(), &dialog);
        sides->addWidget(box, boxes.size() / 2, boxes.size() % 2);
        boxes.append(box);
    }
    layout->addRow(sides);
    auto *erase = new QCheckBox(uiText(u"移除勾选的框线"), &dialog);
    layout->addRow(erase);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QSet<int> edges;
    for (int i = 0; i < boxes.size(); ++i) {
        if (boxes.at(i)->isChecked())
            edges.insert(i);
    }
    current.line = line->currentData().toString();
    editor.applyBorder(Mode::Custom, erase->isChecked() ? Border{} : current, {}, std::move(edges));
}

}

void configureBorderMenu(QToolButton &button, Editor &editor)
{
    auto *popup = menu(&button, true);
    popup->setObjectName(u"sheetBorderMenu"_s);
    popup->setProperty("ribbonWideIcons", true);
    popup->setMinimumWidth(254);

    auto line = std::make_shared<Border>(Border{u"thin"_s, QColor(u"#344c43"_s)});
    auto last = std::make_shared<Preset>(Preset{uiTextView(u"所有框线"), Mode::All, {}, {}});
    const auto apply = [&editor, line](const Preset &preset) {
        auto primary = *line;
        if (!preset.primary.isEmpty())
            primary.line = preset.primary.toString();
        const auto bottom = preset.bottom.isEmpty() ? Border{} : Border{preset.bottom.toString(), line->color};
        editor.applyBorder(preset.mode, primary, bottom);
        editor.focusGrid();
    };
    const auto updateButton = [&button](const Preset &preset, const QIcon &icon) {
        button.setIcon(icon);
        button.setToolTip(uiText(u"应用%1").arg(uiTextView(preset.label)));
    };
    const auto all = presetIcon(*last);
    updateButton(*last, all);
    QObject::connect(&button, &QToolButton::clicked, &button, [last, apply] { apply(*last); });
    for (const auto &group : PresetGroups) {
        for (const auto &preset : group) {
            const auto preview = presetIcon(preset);
            popup->addAction(preview, uiText(preset.label), popup, [last, preset, preview, apply, updateButton] {
                *last = preset;
                updateButton(preset, preview);
                apply(preset);
            });
        }
        popup->addSeparator();
    }

    for (const auto &[label, tool] : {std::pair{uiTextView(u"绘制边框"), Tool::Draw}, {uiTextView(u"绘制边框网格"), Tool::Grid},
                                     {uiTextView(u"擦除边框"), Tool::Erase}}) {
        auto *action = popup->addAction(toolIcon(tool), QString(label), popup, [&editor, line, tool] {
            editor.finishEditing();
            editor.setBorderTool(editor.borderTool() == tool ? Tool::None : tool, *line);
            editor.focusGrid();
        });
        action->setCheckable(true);
        QObject::connect(popup, &QMenu::aboutToShow, action, [&editor, action, tool] {
            action->setChecked(editor.borderTool() == tool);
        });
    }

    const auto updateActiveTool = [&editor, line] {
        const auto tool = editor.borderTool();
        if (tool == Tool::Draw || tool == Tool::Grid)
            editor.setBorderTool(tool, *line);
    };
    auto *colors = popup->addMenu(colorIcon(line->color), uiText(u"线条颜色"));
    populateColors(*colors, {}, [line] { return line->color; }, [line, colors, updateActiveTool](QColor color) {
        line->color = color;
        colors->setIcon(colorIcon(color));
        updateActiveTool();
    });
    auto *types = popup->addMenu(lineIcon(line->line), uiText(u"线型"));
    types->setProperty("ribbonWideIcons", true);
    types->setStyle(popupStyle());
    for (const auto &[code, label] : BorderLines) {
        const auto preview = lineIcon(code);
        auto *action = types->addAction(preview, uiText(label), types, [line, code, preview, types, updateActiveTool] {
            line->line = code.toString();
            types->setIcon(preview);
            updateActiveTool();
        });
        action->setCheckable(true);
        QObject::connect(types, &QMenu::aboutToShow, action, [line, action, code] {
            action->setChecked(line->line == code);
        });
    }
    popup->addSeparator();
    popup->addAction(all, uiText(u"更多边框…"), popup, [&button, &editor, line] {
        moreBorders(button.window(), editor, *line);
        editor.focusGrid();
    });
}

}
