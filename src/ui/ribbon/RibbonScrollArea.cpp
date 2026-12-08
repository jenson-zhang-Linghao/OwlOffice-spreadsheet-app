#include "ui/ribbon/RibbonScrollArea.h"
#include "ui/UiLanguage.h"

#include <QScrollBar>
#include <QToolButton>
#include <QWheelEvent>

using namespace Qt::StringLiterals;

RibbonScrollArea::RibbonScrollArea()
    : m_left(new QToolButton(viewport())), m_right(new QToolButton(viewport()))
{
    setObjectName(u"ribbonScroll"_s);
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);

    auto *bar = horizontalScrollBar();
    const auto configure = [&](QToolButton *button, bool forward) {
        button->setObjectName(forward ? u"ribbonScrollRight"_s : u"ribbonScrollLeft"_s);
        button->setProperty("ribbonScrollArrow", true);
        button->setArrowType(forward ? Qt::RightArrow : Qt::LeftArrow);
        button->setAccessibleName(forward ? hump::uiText(u"向右查看更多工具") : hump::uiText(u"向左查看更多工具"));
        button->setToolTip(button->accessibleName());
        button->setFixedSize(18, 34);
        button->setAutoRepeat(true);
        button->hide();
        connect(button, &QToolButton::clicked, this, [bar, forward] {
            const int step = qMax(48, bar->pageStep() * 3 / 4);
            bar->setValue(bar->value() + (forward ? step : -step));
        });
    };
    configure(m_left, false);
    configure(m_right, true);
    connect(bar, &QScrollBar::rangeChanged, this, &RibbonScrollArea::updateArrows);
    connect(bar, &QScrollBar::valueChanged, this, &RibbonScrollArea::updateArrows);
}

void RibbonScrollArea::resizeEvent(QResizeEvent *event)
{
    QScrollArea::resizeEvent(event);
    updateArrows();
}

void RibbonScrollArea::wheelEvent(QWheelEvent *event)
{
    auto *bar = horizontalScrollBar();
    const auto pixel = event->pixelDelta();
    const auto angle = event->angleDelta();
    const auto horizontal = [](QPoint delta) { return delta.x() ? delta.x() : delta.y(); };
    const int offset = !pixel.isNull() ? horizontal(pixel) : qRound(horizontal(angle) * (72.0 / 120.0));
    if (bar->minimum() == bar->maximum() || !offset || (event->modifiers() & ~Qt::ShiftModifier)) {
        event->ignore();
        return;
    }
    bar->setValue(bar->value() - offset);
    event->accept();
}

void RibbonScrollArea::updateArrows()
{
    const auto *bar = horizontalScrollBar();
    const int top = (viewport()->height() - m_left->height()) / 2;
    m_left->move(0, top);
    m_right->move(viewport()->width() - m_right->width(), top);
    m_left->setVisible(bar->value() > bar->minimum());
    m_right->setVisible(bar->value() < bar->maximum());
    m_left->raise();
    m_right->raise();
}
