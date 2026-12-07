#pragma once

#include <QHash>
#include <QWidget>
#include <functional>

class QAction;
class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QMenu;
class QToolButton;

namespace hump {

class SpreadsheetEditor;

class Ribbon final : public QWidget
{
public:
    Ribbon(SpreadsheetEditor &editor, const QList<QAction *> &fileActions,
           const std::function<void(QMenu &)> &populateRecent, QWidget *parent = nullptr);

private:
    void buildHome(QHBoxLayout *page);
    void buildFormulas(QHBoxLayout *page);
    void buildData(QHBoxLayout *page);
    void buildView(QHBoxLayout *page);
    void buildChartGroup(QHBoxLayout *page);
    void syncSelection();
    void syncView();

    SpreadsheetEditor &m_editor;
    QComboBox *m_font;
    QComboBox *m_size;
    QComboBox *m_format;
    QToolButton *m_bold;
    QToolButton *m_italic;
    QToolButton *m_underline;
    QToolButton *m_strike;
    QToolButton *m_painter;
    QToolButton *m_wrap;
    QToolButton *m_formulas;
    QCheckBox *m_gridLines;
    QCheckBox *m_headings;
    QCheckBox *m_formulaBar;
    QCheckBox *m_viewFormulas;
    QAction *m_freezeAction;
    QHash<Qt::AlignmentFlag, QToolButton *> m_alignment;
    QList<QWidget *> m_editControls;
    QList<QToolButton *> m_chartControls;
};

}
