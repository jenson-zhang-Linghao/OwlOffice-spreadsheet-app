#pragma once

#include "formula/FormulaAssistance.h"

#include <QObject>
#include <QList>
#include <QPointer>
#include <QString>

class QFrame;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QWidget;

namespace hump {

class FormulaAssist final : public QObject
{
public:
    explicit FormulaAssist(QWidget &surface);
    void refresh(QLineEdit *editor, bool offerCompletion);
    void suspend();
    void hide();
    bool hasChoices(const QLineEdit *editor) const;
    bool handleKey(QLineEdit *editor, QKeyEvent *event);

private:
    void accept(int row);
    void place();

    QWidget &m_surface;
    QFrame *m_popup;
    QLabel *m_signature;
    QListWidget *m_list;
    QPointer<QLineEdit> m_editor;
    std::optional<FormulaToken> m_token;
    QList<int> m_autoClosers;
    QString m_previousText;
    QString m_dismissedText;
    int m_dismissedCursor = -1;
    bool m_offerCompletion = true;
};

}
