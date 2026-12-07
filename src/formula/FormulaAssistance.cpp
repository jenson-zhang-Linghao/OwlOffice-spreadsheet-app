#include "formula/FormulaAssistance.h"

#include <QList>

namespace hump {
namespace {

struct Call
{
    QChar opener;
    const FunctionInfo *function;
    int argument = 0;
};

bool nameCharacter(QChar ch)
{
    return ch.isLetterOrNumber() || ch == u'_' || ch == u'.';
}

qsizetype nameStart(QStringView text, qsizetype end)
{
    while (end > 0 && nameCharacter(text.at(end - 1)))
        --end;
    return end;
}

const FunctionInfo *functionBefore(QStringView text)
{
    text = text.trimmed();
    auto name = text.sliced(nameStart(text, text.size()));
    while (name.startsWith(u"_xlfn.", Qt::CaseInsensitive) || name.startsWith(u"_xlws.", Qt::CaseInsensitive))
        name = name.sliced(6);
    return functionInfo(name);
}

struct Scan
{
    QList<Call> calls;
    bool quoted = false;
};

Scan scan(QStringView text, qsizetype end)
{
    Scan context;
    QChar quote;
    for (qsizetype index = 0; index < end; ++index) {
        const auto ch = text.at(index);
        if (!quote.isNull()) {
            if (ch == quote) {
                if (index + 1 < end && text.at(index + 1) == quote)
                    ++index;
                else
                    quote = {};
            }
            continue;
        }
        if (!context.calls.isEmpty() && context.calls.last().opener == u'[') {
            if (ch == u']')
                context.calls.removeLast();
            else if (ch == u'[')
                context.calls.append({ch, nullptr});
            continue;
        }
        if (ch == u'\'' || ch == u'"') {
            quote = ch;
        } else if (ch == u'(' || ch == u'{' || ch == u'[') {
            context.calls.append({ch, ch == u'(' ? functionBefore(text.left(index)) : nullptr});
        } else if (ch == u')' || ch == u'}') {
            const auto opener = ch == u')' ? u'(' : u'{';
            if (!context.calls.isEmpty() && context.calls.last().opener == opener)
                context.calls.removeLast();
        } else if ((ch == u',' || ch == u';') && !context.calls.isEmpty() && context.calls.last().opener == u'(') {
            ++context.calls.last().argument;
        }
    }
    context.quoted = !quote.isNull() || (!context.calls.isEmpty() && context.calls.last().opener == u'[');
    return context;
}

const QStringView OperandAfter = u"=+-*/^&(<>,;:";

}

FormulaCaret formulaCaret(QStringView text, qsizetype position)
{
    FormulaCaret result;
    if (position < 0 || position > text.size() || !text.trimmed().startsWith(u'='))
        return result;
    const auto state = scan(text, position);
    for (auto it = state.calls.crbegin(); it != state.calls.crend(); ++it) {
        if (it->function) {
            result.function = it->function;
            result.argument = it->argument;
            break;
        }
    }
    if (state.quoted)
        return result;
    const auto start = nameStart(text, position);
    if (start == position || !text.at(start).isLetter())
        return result;
    const auto preceding = text.left(start).trimmed();
    if (preceding.isEmpty() || !OperandAfter.contains(preceding.back()))
        return result;
    auto end = position;
    while (end < text.size() && nameCharacter(text.at(end)))
        ++end;
    const auto following = text.sliced(end).trimmed();
    if (!following.isEmpty() && QStringView(u"!:[$").contains(following.front()))
        return result;
    result.completion = FormulaToken{start, end};
    return result;
}

bool canPointAtFormulaOperand(QStringView text, qsizetype start, qsizetype end)
{
    if (start < 0 || end < start || end > text.size() || !text.trimmed().startsWith(u'='))
        return false;
    const auto before = text.left(start).trimmed();
    const auto after = text.sliced(end).trimmed();
    return !before.isEmpty() && OperandAfter.contains(before.back()) && !scan(text, start).quoted
        && (after.isEmpty() || QStringView(u")+-*/^&<>=,;:%").contains(after.front()));
}

}
