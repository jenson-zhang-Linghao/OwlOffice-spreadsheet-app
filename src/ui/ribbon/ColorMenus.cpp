#include "ui/ribbon/ColorMenus.h"
#include "ui/UiLanguage.h"
#include "ui/ribbon/RibbonWidgets.h"

#include <QApplication>
#include <QColorDialog>
#include <QGridLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QWidgetAction>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump::ribbon {
namespace {

constexpr int Columns = 10;
constexpr QRgb ThemeColors[] = {0xffffff, 0x000000, 0xe7e6e6, 0x44546a, 0x5b9bd5,
                                0xed7d31, 0xa5a5a5, 0xffc000, 0x4472c4, 0x70ad47};
constexpr qreal AccentTints[] = {0.0, 0.8, 0.6, 0.4, -0.25, -0.5};
constexpr qreal WhiteTints[] = {0.0, -0.05, -0.15, -0.25, -0.35, -0.5};
constexpr qreal BlackTints[] = {0.0, 0.5, 0.35, 0.25, 0.15, 0.05};
constexpr std::pair<QStringView, QRgb> StandardColors[] = {
    {u"深红", 0xc00000}, {u"红色", 0xff0000}, {u"橙色", 0xffc000}, {u"黄色", 0xffff00},
    {u"浅绿", 0x92d050}, {u"绿色", 0x00b050}, {u"浅蓝", 0x00b0f0}, {u"蓝色", 0x0070c0},
    {u"深蓝", 0x002060}, {u"紫色", 0x7030a0}
};

QColor tint(QRgb rgb, qreal amount)
{
    const auto channel = [amount](int value) {
        return qRound(amount < 0 ? value * (1 + amount) : value + (255 - value) * amount);
    };
    return QColor(channel(qRed(rgb)), channel(qGreen(rgb)), channel(qBlue(rgb)));
}

void closeMenuChain(QMenu &menu)
{
    for (auto *popup = &menu; popup; popup = qobject_cast<QMenu *>(popup->parentWidget()))
        popup->close();
}

QIcon colorIndicator(QStringView artwork, QColor color)
{
    const QSize size(18, 18);
    QPixmap pixels(size * 2);
    pixels.setDevicePixelRatio(2);
    pixels.fill(Qt::transparent);
    QPainter painter(&pixels);
    icon(artwork).paint(&painter, QRect(0, 0, 18, 16));
    const QRect mark(1, 15, 16, 3);
    if (color.isValid()) {
        painter.fillRect(mark, color);
        if (color.lightness() > 220) {
            painter.setPen(QColor(u"#6f8077"_s));
            painter.drawRect(mark.adjusted(0, 0, -1, -1));
        }
    } else {
        painter.setPen(QPen(QColor(u"#72877c"_s), 1, Qt::DashLine));
        painter.drawLine(mark.left(), mark.center().y(), mark.right(), mark.center().y());
    }
    painter.end();
    return QIcon(pixels);
}

class ColorGallery final : public QWidget
{
public:
    ColorGallery(QMenu &menu, const QString &reset, std::function<QColor()> current,
                 std::function<void(QColor)> apply)
        : m_menu(menu), m_current(std::move(current)), m_apply(std::move(apply))
    {
        setObjectName(u"ribbonColorGallery"_s);
        setStyleSheet(uR"(
            QWidget#ribbonColorGallery { background: white; }
            QWidget#ribbonColorGallery QLabel { color: #626b76; font-size: 13px; }
            QToolButton[ribbonSwatch="true"] {
                border: 1px solid #d4dbe3; border-radius: 3px; padding: 0; background: white;
            }
            QToolButton[ribbonSwatch="true"]:hover { background: #eff6fc; border-color: #9abce0; }
            QToolButton[ribbonSwatch="true"]:checked { background: #e7f1fb; border: 2px solid #2b579a; }
            QToolButton[ribbonSwatch="true"]:focus { border: 2px solid #2b579a; }
        )"_s);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(11, 7, 11, 7);
        layout->setSpacing(5);
        if (!reset.isEmpty()) {
            m_reset = menu.addAction(reset, this, [this] { m_apply({}); });
            m_reset->setCheckable(true);
        }
        auto *action = new QWidgetAction(&menu);
        m_scroll = new QScrollArea;
        m_scroll->setFrameShape(QFrame::NoFrame);
        m_scroll->setWidgetResizable(true);
        m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_scroll->setFocusPolicy(Qt::NoFocus);
        m_scroll->setWidget(this);
        action->setDefaultWidget(m_scroll);
        menu.addAction(action);
        menu.installEventFilter(this);

        auto *theme = section(layout, uiText(u"主题颜色"));
        for (size_t row = 0; row < std::size(AccentTints); ++row) {
            for (int column = 0; column < Columns; ++column) {
                const auto amount = column == 0 ? WhiteTints[row] : column == 1 ? BlackTints[row] : AccentTints[row];
                addSwatch(theme, tint(ThemeColors[column], amount));
            }
        }
        auto *standard = section(layout, uiText(u"标准色"));
        for (const auto &[name, rgb] : StandardColors)
            addSwatch(standard, QColor::fromRgb(rgb), uiTextView(name));
        m_fixedCount = int(m_tiles.size());

        m_recent = new QWidget(this);
        auto *recentLayout = new QVBoxLayout(m_recent);
        recentLayout->setContentsMargins(0, 2, 0, 0);
        recentLayout->setSpacing(4);
        m_recentGrid = section(recentLayout, uiText(u"最近使用"));
        layout->addWidget(m_recent);
        m_recent->hide();

        connect(&menu, &QMenu::aboutToShow, this, [this] { refresh(); });
        menu.addSeparator();
        menu.addAction(uiText(u"更多颜色…"), this, [this] {
            const auto active = m_current();
            auto *owner = m_menu.parentWidget();
            while (auto *popup = qobject_cast<QMenu *>(owner))
                owner = popup->parentWidget();
            closeMenuChain(m_menu);
            const auto color = QColorDialog::getColor(active.isValid() ? active : QColor(Qt::black),
                                                       owner ? owner->window() : nullptr, uiText(u"更多颜色"));
            if (!color.isValid())
                return;
            remember(color);
            m_apply(color);
        });
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() != QEvent::KeyPress)
            return QWidget::eventFilter(object, event);
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (object == &m_menu) {
            if (key == Qt::Key_Tab && !m_tiles.isEmpty() && !isAncestorOf(QApplication::focusWidget())) {
                auto *tile = m_selected ? m_selected : m_tiles.first();
                focus(tile);
                return true;
            }
            return QWidget::eventFilter(object, event);
        }
        auto *tile = qobject_cast<QToolButton *>(object);
        const int index = int(m_tiles.indexOf(tile));
        if (index < 0)
            return QWidget::eventFilter(object, event);
        if (key == Qt::Key_Escape) {
            m_menu.close();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            tile->click();
            return true;
        }
        int target = index;
        switch (key) {
        case Qt::Key_Left: if (index % Columns > 0) --target; break;
        case Qt::Key_Right: if (index % Columns < Columns - 1) ++target; break;
        case Qt::Key_Up: target -= Columns; break;
        case Qt::Key_Down: target += Columns; break;
        default: return QWidget::eventFilter(object, event);
        }
        if (target >= 0 && target < m_tiles.size())
            focus(m_tiles.at(target));
        return true;
    }

private:
    void focus(QToolButton *tile)
    {
        tile->setFocus(Qt::TabFocusReason);
        m_scroll->ensureWidgetVisible(tile, 0, 4);
    }

    QGridLayout *section(QVBoxLayout *layout, const QString &title)
    {
        layout->addWidget(new QLabel(title, this));
        auto *grid = new QGridLayout;
        grid->setSpacing(2);
        layout->addLayout(grid);
        return grid;
    }

    void addSwatch(QGridLayout *grid, QColor color, QStringView name = {})
    {
        auto *tile = new QToolButton(this);
        tile->setProperty("ribbonSwatch", true);
        tile->setProperty("swatchColor", color);
        tile->setCheckable(true);
        tile->setFocusPolicy(Qt::StrongFocus);
        tile->setAccessibleName(name.isEmpty() ? color.name().toUpper()
                                                : u"%1 (%2)"_s.arg(name, color.name().toUpper()));
        tile->setToolTip(tile->accessibleName());
        tile->setIcon(swatch(color));
        tile->setIconSize(QSize(16, 16));
        tile->setFixedSize(21, 21);
        tile->installEventFilter(this);
        connect(tile, &QToolButton::clicked, this, [this, color] {
            closeMenuChain(m_menu);
            remember(color);
            m_apply(color);
        });
        const int index = grid->count();
        grid->addWidget(tile, index / Columns, index % Columns);
        m_tiles.append(tile);
    }

    bool predefined(QColor color) const
    {
        for (int i = 0; i < m_fixedCount; ++i) {
            if (m_tiles.at(i)->property("swatchColor").value<QColor>() == color)
                return true;
        }
        return false;
    }

    void remember(QColor color)
    {
        if (!color.isValid() || predefined(color))
            return;
        m_history.removeAll(color);
        m_history.prepend(color);
        if (m_history.size() > Columns)
            m_history.removeLast();
    }

    void refresh()
    {
        const auto active = m_current();
        remember(active);
        if (m_reset)
            m_reset->setChecked(!active.isValid());
        m_selected = nullptr;
        while (auto *item = m_recentGrid->takeAt(0)) {
            auto *tile = static_cast<QToolButton *>(item->widget());
            m_tiles.removeOne(tile);
            delete tile;
            delete item;
        }
        for (const auto &color : m_history)
            addSwatch(m_recentGrid, color);
        m_recent->setVisible(!m_history.isEmpty());

        for (auto *tile : m_tiles) {
            const bool checked = !m_selected && tile->property("swatchColor").value<QColor>() == active;
            tile->setChecked(checked);
            if (checked)
                m_selected = tile;
        }
        layout()->activate();
        const auto natural = sizeHint();
        const auto *owner = m_menu.parentWidget();
        const auto *screen = owner ? owner->screen() : m_menu.screen();
        const int menuRows = m_reset ? 2 : 1;
        const int chrome = menuRows * (m_menu.fontMetrics().height() + 12) + 18;
        const int height = screen ? qMin(natural.height(), qMax(100, screen->availableGeometry().height() - chrome))
                                  : natural.height();
        const int extraWidth = height < natural.height() ? m_scroll->verticalScrollBar()->sizeHint().width() : 0;
        m_scroll->setFixedSize(natural.width() + extraWidth, height);
        m_scroll->verticalScrollBar()->setValue(0);
    }

    QMenu &m_menu;
    std::function<QColor()> m_current;
    std::function<void(QColor)> m_apply;
    QAction *m_reset = nullptr;
    QScrollArea *m_scroll;
    QWidget *m_recent;
    QGridLayout *m_recentGrid;
    int m_fixedCount = 0;
    QList<QToolButton *> m_tiles;
    QList<QColor> m_history;
    QToolButton *m_selected = nullptr;
};

}

QIcon swatch(QColor color)
{
    QPixmap pixels(32, 32);
    pixels.setDevicePixelRatio(2);
    pixels.fill(Qt::transparent);
    QPainter painter(&pixels);
    painter.fillRect(QRect(1, 1, 14, 14), color);
    painter.setPen(QColor(u"#9eb1a5"_s));
    painter.drawRect(1, 1, 13, 13);
    painter.end();
    return QIcon(pixels);
}

void populateColors(QMenu &menu, const QString &reset, std::function<QColor()> current,
                    std::function<void(QColor)> apply)
{
    new ColorGallery(menu, reset, std::move(current), std::move(apply));
}

void configureColorButton(QToolButton &button, QStringView artwork, QColor initial, const QString &reset,
                          std::function<QColor()> current, std::function<void(QColor)> apply)
{
    auto *popup = ribbon::menu(&button, true);
    button.setIcon(colorIndicator(artwork, initial));
    auto last = std::make_shared<QColor>(initial);
    const auto select = [&button, artwork = artwork.toString(), last, apply = std::move(apply)](QColor color) {
        *last = color;
        button.setIcon(colorIndicator(artwork, color));
        apply(color);
    };
    populateColors(*popup, reset, std::move(current), select);
    QObject::connect(&button, &QToolButton::clicked, &button, [last, select] { select(*last); });
}

}
