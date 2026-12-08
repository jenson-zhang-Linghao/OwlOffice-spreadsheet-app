#include "editor/FormulaAssist.h"
#include "ui/UiLanguage.h"

#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollBar>
#include <QVBoxLayout>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {

FormulaAssist::FormulaAssist(QWidget &surface)
    : QObject(&surface), m_surface(surface), m_popup(new QFrame(&surface)),
      m_signature(new QLabel(m_popup)), m_list(new QListWidget(m_popup))
{
    m_popup->setObjectName(u"formulaAssist"_s);
    m_popup->setFocusPolicy(Qt::NoFocus);
    m_popup->setStyleSheet(uR"(
        QFrame#formulaAssist { background: white; border: 1px solid #c9d3de; border-radius: 4px; }
        QLabel#formulaArgumentHint { color: #243247; padding: 5px 9px; font-size: 13px; }
        QListWidget#formulaSuggestions { background: white; border: 0; outline: 0; font-size: 13px; }
        QListWidget#formulaSuggestions::item { padding: 3px 8px; color: #243247; }
        QListWidget#formulaSuggestions::item:selected { background: #e7f1fb; color: #243247; }
    )"_s);
    auto *layout = new QVBoxLayout(m_popup);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    m_signature->setObjectName(u"formulaArgumentHint"_s);
    m_signature->setTextFormat(Qt::RichText);
    m_signature->setWordWrap(true);
    layout->addWidget(m_signature);
    m_list->setObjectName(u"formulaSuggestions"_s);
    m_list->setAccessibleName(uiText(u"函数建议"));
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->verticalScrollBar()->setFocusPolicy(Qt::NoFocus);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setUniformItemSizes(true);
    layout->addWidget(m_list);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { accept(m_list->row(item)); });
    m_popup->hide();
}

void FormulaAssist::refresh(QLineEdit *editor, bool offerCompletion)
{
    const auto text = editor->text();
    if (m_editor != editor) {
        m_dismissedCursor = -1;
        m_autoClosers.clear();
        m_editor = editor;
    } else if (!m_autoClosers.isEmpty() && text != m_previousText) {
        // Carry generated closing parentheses across edits to the text before them.
        int start = 0;
        int oldEnd = int(m_previousText.size());
        int newEnd = int(text.size());
        while (start < oldEnd && start < newEnd && text.at(start) == m_previousText.at(start))
            ++start;
        while (oldEnd > start && newEnd > start && text.at(newEnd - 1) == m_previousText.at(oldEnd - 1)) {
            --oldEnd;
            --newEnd;
        }
        m_autoClosers.removeIf([=](int position) { return position >= start && position < oldEnd; });
        for (auto &position : m_autoClosers) {
            if (position >= oldEnd)
                position += newEnd - oldEnd;
        }
    }
    m_previousText = text;
    m_offerCompletion = offerCompletion;
    const auto cursor = editor->cursorPosition();
    if (m_dismissedCursor != cursor || m_dismissedText != text)
        m_dismissedCursor = -1;
    const auto caret = formulaCaret(text, cursor);
    if (caret.function) {
        QString signature = caret.function->name.toString().toHtmlEscaped() + u'(';
        const auto parameters = caret.function->parameters.toString().split(u", "_s, Qt::SkipEmptyParts);
        const int active = parameters.endsWith(u"…"_s) ? qMin(caret.argument, int(parameters.size()) - 1) : caret.argument;
        for (int index = 0; index < parameters.size(); ++index) {
            if (index)
                signature += u", "_s;
            const auto parameter = parameters.at(index).toHtmlEscaped();
            signature += index == active ? u"<b>%1</b>"_s.arg(parameter) : parameter;
        }
        m_signature->setText(signature + u')');
    }
    m_signature->setVisible(caret.function != nullptr);

    m_token = offerCompletion && m_dismissedCursor < 0 && !editor->hasSelectedText() ? caret.completion : std::nullopt;
    QList<const FunctionInfo *> choices;
    if (m_token) {
        const auto prefix = QStringView(text).sliced(m_token->start, cursor - m_token->start);
        const auto suffix = QStringView(text).sliced(m_token->end).trimmed();
        for (const auto &function : functionCatalog()) {
            if (function.name.startsWith(prefix, Qt::CaseInsensitive)
                && !(suffix.startsWith(u'(') && function.name.compare(prefix, Qt::CaseInsensitive) == 0))
                choices.append(&function);
        }
        std::sort(choices.begin(), choices.end(), [](const FunctionInfo *a, const FunctionInfo *b) {
            return a->name.size() == b->name.size() ? a->name < b->name : a->name.size() < b->name.size();
        });
    }
    const auto *previous = m_list->currentItem();
    const auto selected = previous ? previous->data(Qt::UserRole).toString() : QString{};
    m_list->clear();
    for (const auto *function : choices) {
        auto *item = new QListWidgetItem(u"%1　%2"_s.arg(function->name, function->description), m_list);
        item->setData(Qt::UserRole, function->name.toString());
        item->setToolTip(function->description.toString());
        if (function->name == selected)
            m_list->setCurrentItem(item);
    }
    if (!choices.isEmpty()) {
        if (!m_list->currentItem())
            m_list->setCurrentRow(0);
        const auto height = qMax(22, m_list->sizeHintForRow(0));
        m_list->setFixedHeight(qMin(6, int(choices.size())) * height + 2);
    }
    m_list->setVisible(!choices.isEmpty());
    place();
}

void FormulaAssist::hide()
{
    m_popup->hide();
    m_editor.clear();
    m_token.reset();
    m_dismissedCursor = -1;
    m_autoClosers.clear();
    m_previousText.clear();
}

void FormulaAssist::suspend()
{
    m_popup->hide();
}

bool FormulaAssist::hasChoices(const QLineEdit *editor) const
{
    return m_editor == editor && m_token && m_list->isVisible() && m_list->count() > 0;
}

bool FormulaAssist::handleKey(QLineEdit *editor, QKeyEvent *event)
{
    const int cursor = editor->cursorPosition();
    if (m_editor == editor && !editor->hasSelectedText() && !(event->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier))
        && event->text() == u")" && m_autoClosers.removeOne(cursor)) {
        editor->setCursorPosition(cursor + 1);
        return true;
    }
    if (!hasChoices(editor) || (event->modifiers() & ~Qt::KeypadModifier))
        return false;
    switch (event->key()) {
    case Qt::Key_Tab:
        accept(m_list->currentRow());
        return true;
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown: {
        const int offset = event->key() == Qt::Key_Up ? -1 : event->key() == Qt::Key_Down ? 1
            : event->key() == Qt::Key_PageUp ? -6 : 6;
        m_list->setCurrentRow(qBound(0, m_list->currentRow() + offset, m_list->count() - 1));
        m_list->scrollToItem(m_list->currentItem());
        return true;
    }
    case Qt::Key_Escape:
        m_dismissedCursor = editor->cursorPosition();
        m_dismissedText = editor->text();
        refresh(editor, m_offerCompletion);
        return true;
    default:
        return false;
    }
}

void FormulaAssist::accept(int row)
{
    if (!m_editor || !m_token || row < 0 || row >= m_list->count())
        return;
    auto *editor = m_editor.data();
    const auto token = *m_token;
    const auto name = m_list->item(row)->data(Qt::UserRole).toString();
    const auto text = editor->text();
    auto opening = token.end;
    while (opening < text.size() && text.at(opening).isSpace())
        ++opening;
    const bool hasParenthesis = opening < text.size() && text.at(opening) == u'(';
    const auto insert = hasParenthesis ? name : name + u"()"_s;
    if (text.size() + insert.size() - (token.end - token.start) > editor->maxLength())
        return;
    editor->setSelection(int(token.start), int(token.end - token.start));
    editor->insert(insert);
    const int position = int(token.start + name.size() + 1 + (hasParenthesis ? opening - token.end : 0));
    if (!hasParenthesis)
        m_autoClosers.append(position);
    editor->setCursorPosition(position);
    refresh(editor, m_offerCompletion);
}

void FormulaAssist::place()
{
    if (!m_editor || (m_signature->isHidden() && m_list->isHidden()) || m_surface.width() < 100) {
        m_popup->hide();
        return;
    }
    const int listWidth = m_list->isHidden() ? 0 : m_list->sizeHintForColumn(0) + 28;
    const int width = qMin(m_surface.width() - 8, qMax(listWidth, m_signature->isHidden() ? 200 : m_signature->sizeHint().width() + 2));
    m_popup->setFixedWidth(width);
    m_popup->adjustSize();
    const auto editorTop = m_surface.mapFromGlobal(m_editor->mapToGlobal(QPoint()));
    const auto cursor = m_editor->inputMethodQuery(Qt::ImCursorRectangle).toRect().left();
    const int x = qBound(4, editorTop.x() + cursor, qMax(4, m_surface.width() - m_popup->width() - 4));
    const int below = editorTop.y() + m_editor->height() + 3;
    const int maximumY = qMax(0, m_surface.height() - m_popup->height());
    const int y = below <= maximumY ? qMax(0, below) : qBound(0, editorTop.y() - m_popup->height() - 3, maximumY);
    m_popup->setAttribute(Qt::WA_TransparentForMouseEvents, m_list->isHidden());
    m_popup->move(x, y);
    m_popup->show();
    m_popup->raise();
}

}
