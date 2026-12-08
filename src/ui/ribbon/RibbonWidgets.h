#pragma once

#include "ui/ribbon/RibbonMenus.h"
#include "ui/UiLanguage.h"

#include <QBoxLayout>
#include <QFrame>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QToolButton>
#include <functional>

namespace hump::ribbon {

inline QIcon icon(QStringView name)
{
    return name.isEmpty() ? QIcon{} : QIcon(QStringLiteral(":/ribbon/") + name + QStringLiteral(".png"));
}

inline QIcon tintedIcon(QStringView name, const QColor &color)
{
    auto pixels = icon(name).pixmap(64, 64);
    if (pixels.isNull())
        return {};
    QPainter painter(&pixels);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixels.rect(), color);
    painter.end();
    return QIcon(pixels);
}

inline QHBoxLayout *row(QVBoxLayout *parent)
{
    auto *result = new QHBoxLayout;
    result->setSpacing(3);
    parent->addLayout(result);
    return result;
}

inline QVBoxLayout *group(QHBoxLayout *page, const QString &caption, bool showCaption = true)
{
    auto *frame = new QFrame;
    frame->setObjectName(QStringLiteral("ribbonGroup"));
    frame->setAccessibleName(caption);
    auto *outer = new QVBoxLayout(frame);
    outer->setContentsMargins(9, 4, 10, 4);
    outer->setSpacing(3);
    auto *tools = new QVBoxLayout;
    tools->setSpacing(3);
    tools->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    outer->addLayout(tools, 1);
    if (showCaption) {
        auto *label = new QLabel(caption, frame);
        label->setObjectName(QStringLiteral("ribbonCaption"));
        label->setAlignment(Qt::AlignCenter);
        outer->addWidget(label);
    }
    page->addWidget(frame);
    return tools;
}

enum class Button { Icon, Text, Large };

inline QToolButton *tool(QLayout *layout, const QString &text, const QString &description,
                         const std::function<void()> &command, bool checkable,
                         const QIcon &artwork, Button kind)
{
    auto *result = new QToolButton;
    result->setText(text);
    result->setAccessibleName(description);
    result->setToolTip(description);
    result->setFocusPolicy(Qt::NoFocus);
    result->setCheckable(checkable);
    result->setIcon(artwork);
    if (!artwork.isNull()) {
        result->setIconSize(kind == Button::Large ? QSize(24, 24) : QSize(17, 17));
        result->setToolButtonStyle(kind == Button::Icon ? Qt::ToolButtonIconOnly
            : kind == Button::Large ? Qt::ToolButtonTextUnderIcon : Qt::ToolButtonTextBesideIcon);
        result->setFixedHeight(kind == Button::Large ? 63 : 25);
        auto font = result->font();
        if (uiLanguage() == UiLanguage::English)
            font.setPixelSize(14);
        const int labelWidth = QFontMetrics(font).horizontalAdvance(text);
        result->setMinimumWidth(kind == Button::Large ? qMax(51, labelWidth + 24)
            : kind == Button::Icon ? 26 : qMax(52, labelWidth + 35));
    }
    layout->addWidget(result);
    if (command)
        QObject::connect(result, &QToolButton::clicked, result, command);
    return result;
}

inline QToolButton *tool(QLayout *layout, const QString &text, const QString &description,
                         const std::function<void()> &command = {}, bool checkable = false,
                         QStringView artwork = {}, Button kind = Button::Text)
{
    return tool(layout, text, description, command, checkable, icon(artwork), kind);
}

}
