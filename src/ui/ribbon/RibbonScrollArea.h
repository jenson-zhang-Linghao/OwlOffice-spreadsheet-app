#pragma once

#include <QScrollArea>

class QToolButton;

class RibbonScrollArea final : public QScrollArea
{
public:
    RibbonScrollArea();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void updateArrows();

    QToolButton *m_left;
    QToolButton *m_right;
};
