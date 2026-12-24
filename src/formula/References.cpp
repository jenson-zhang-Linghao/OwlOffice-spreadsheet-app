#include "formula/References.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

const auto SheetQualifier = u"(?<sheet>'(?:[^']|'')+'|(?:\\[[^\\[\\]'!\\r\\n]+\\])?[\\p{L}\\p{N}_\\\\][\\p{L}\\p{N}_.\\\\]*)!"_s;
const auto OptionalSheet = u"(?:"_s + SheetQualifier + u")?"_s;
const auto ReferenceCell = uR"((?<cell>\$?[a-z]{1,3}\$?[1-9][0-9]{0,6})(?![\p{L}\p{N}_.(]))"_s;
const auto NameIdentifier = uR"((?<name>[\p{L}_\\][\p{L}\p{N}_.]*))"_s;
const QRegularExpression Reference(OptionalSheet + ReferenceCell, QRegularExpression::CaseInsensitiveOption);
const auto QualifiedName = OptionalSheet + NameIdentifier;
const auto WholeArea = uR"((?:(?<c1>\$?[a-z]{1,3})\s*:\s*(?<c2>\$?[a-z]{1,3})|(?<r1>\$?[1-9][0-9]{0,6})\s*:\s*(?<r2>\$?[1-9][0-9]{0,6}))(?![\p{L}\p{N}_.]))"_s;
const auto FormulaToken = OptionalSheet + u"(?:"_s + WholeArea + u"|" + ReferenceCell + u"|" + NameIdentifier + u")";
const auto OtherTokens = uR"rx("(?:[^"]|"")*"|#[\p{L}/]+[!?]?|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[Ee][+-]?[0-9]+)?(?![\p{L}\p{N}_.!])|)rx"_s;
const auto Bracketed = uR"(\[(?:[^\[\]]|\[[^\[\]]*\])*\])"_s;
const QRegularExpression FormulaTokens(OtherTokens + FormulaToken + u"|" + Bracketed, Reference.patternOptions());

QString unquote(QString sheet)
{
    if (!sheet.startsWith(u'\''))
        return sheet;
    return sheet.sliced(1, sheet.size() - 2).replace(u"''"_s, u"'"_s);
}

QString quote(QString sheet)
{
    return u'\'' + sheet.replace(u"'"_s, u"''"_s) + u"'!"_s;
}

void applyQualifier(FormulaReference &ref, QString sheet)
{
    ref.sheet = unquote(std::move(sheet));
    ref.qualified = !ref.sheet.isEmpty();
    const auto open = ref.sheet.lastIndexOf(u'[');
    const auto close = open >= 0 ? ref.sheet.indexOf(u']', open + 1) : -1;
    if (close > open + 1) {
        ref.directory = ref.sheet.left(open);
        ref.workbook = ref.sheet.sliced(open + 1, close - open - 1);
        ref.sheet = ref.sheet.sliced(close + 1);
    }
}

FormulaReference matchedReference(const QRegularExpressionMatch &match)
{
    const auto cell = match.capturedView(u"cell");
    FormulaReference ref{Address::parse(cell), {}, cell.lastIndexOf(u'$') > 0, cell.startsWith(u'$')};
    applyQualifier(ref, match.captured(u"sheet"));
    return ref;
}

QString spelling(const FormulaReference &reference, QStringView prefix)
{
    if (!reference.address.isValid())
        return u"#REF!"_s;
    QString result = prefix.toString();
    if (reference.absoluteColumn)
        result += u'$';
    result += columnName(reference.address.column);
    if (reference.absoluteRow)
        result += u'$';
    return result + QString::number(reference.address.row + 1);
}

QString areaEndpoint(bool columns, int index, bool absolute)
{
    const auto label = columns ? columnName(index) : QString::number(index + 1);
    return absolute ? u'$' + label : label;
}

struct ReferenceToken
{
    FormulaReference reference;
    QStringView prefix;
    QStringView raw;
};

template<class Rewrite>
QString rewriteReferences(const QString &formula, Rewrite rewrite)
{
    QString result;
    qsizetype pos = 0;
    auto matches = FormulaTokens.globalMatch(formula);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(formula).sliced(pos, match.capturedStart() - pos);
        const auto raw = match.capturedView();
        if (match.hasCaptured(u"cell")) {
            const auto ref = matchedReference(match);
            result += ref.address.isValid()
                ? rewrite(ReferenceToken{ref, raw.left(raw.size() - match.capturedLength(u"cell")), raw},
                          match.capturedStart(), match.capturedEnd())
                : raw.toString();
        } else {
            result += raw;
        }
        pos = match.capturedEnd();
    }
    result += QStringView(formula).sliced(pos);
    return result;
}

template<class Rewrite>
QString rewriteWorkbookAreas(const QString &formula, Rewrite rewrite)
{
    if (!formula.contains(u':'))
        return formula;
    static const QRegularExpression tokens(uR"rx("(?:[^"]|"")*"|(?<![\p{L}\p{N}_.\]$]))rx"_s
        + OptionalSheet + WholeArea + u"|" + Bracketed, Reference.patternOptions());
    QString result;
    qsizetype pos = 0;
    auto matches = tokens.globalMatch(formula);
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (!match.hasCaptured(u"c1") && !match.hasCaptured(u"r1"))
            continue;
        const bool columns = match.hasCaptured(u"c1");
        const auto first = match.capturedView(columns ? u"c1" : u"r1");
        const auto last = match.capturedView(columns ? u"c2" : u"r2");
        const auto value = [columns](QStringView endpoint) {
            return columns ? Address::parse(endpoint.toString() + u'1').column
                : Address::parse(u'A' + endpoint.toString()).row;
        };
        const int a = value(first);
        const int b = value(last);
        if (a < 0 || b < 0)
            continue;
        const auto prefixLength = match.capturedStart(columns ? u"c1" : u"r1") - match.capturedStart();
        const auto replacement = rewrite(match.capturedView().left(prefixLength), columns, a, b,
                                         first.startsWith(u'$'), last.startsWith(u'$'));
        if (replacement.isNull())
            continue;
        result += QStringView(formula).sliced(pos, match.capturedStart() - pos);
        result += replacement;
        pos = match.capturedEnd();
    }
    return pos == 0 ? formula : result + QStringView(formula).sliced(pos);
}

}

std::optional<FormulaNameReference> formulaNameAt(const QString &formula, qsizetype offset)
{
    static const QRegularExpression pattern(QualifiedName);
    const auto match = pattern.match(formula, offset, QRegularExpression::NormalMatch,
                                     QRegularExpression::AnchorAtOffsetMatchOption);
    if (!match.hasMatch())
        return std::nullopt;
    FormulaReference qualifier;
    applyQualifier(qualifier, match.captured(u"sheet"));
    if (!qualifier.workbook.isEmpty())
        return std::nullopt;
    return FormulaNameReference{match.captured(u"name"), qualifier.sheet, match.capturedLength()};
}

QString rewriteFormulaNames(const QString &formula,
                            const std::function<QString(const FormulaNameReference &, QStringView)> &rewrite)
{
    QString result;
    qsizetype pos = 0;
    auto matches = FormulaTokens.globalMatch(formula);
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (!match.hasCaptured(u"name") && (!match.hasCaptured(u"cell") || matchedReference(match).address.isValid()))
            continue;
        const auto suffix = QStringView(formula).sliced(match.capturedEnd()).trimmed();
        if (suffix.startsWith(u'(') || suffix.startsWith(u'['))
            continue;
        const auto ref = formulaNameAt(formula, match.capturedStart());
        if (!ref || ref->length != match.capturedLength() || (ref->sheet.isEmpty() && (ref->name.compare(u"TRUE", Qt::CaseInsensitive) == 0
                                             || ref->name.compare(u"FALSE", Qt::CaseInsensitive) == 0)))
            continue;
        const auto replacement = rewrite(*ref, match.capturedView());
        if (replacement.isNull())
            continue;
        result += QStringView(formula).sliced(pos, match.capturedStart() - pos);
        result += replacement;
        pos = match.capturedEnd();
    }
    return pos == 0 ? formula : result + QStringView(formula).sliced(pos);
}

QString absoluteFormulaRange(QStringView sheet, Range range)
{
    if (!range.isValid())
        return {};
    const auto prefix = quote(sheet.toString());
    if (range.first.row == 0 && range.last.row == MaxRows - 1)
        return prefix + u'$' + columnName(range.first.column) + u":$" + columnName(range.last.column);
    if (range.first.column == 0 && range.last.column == MaxColumns - 1)
        return prefix + u'$' + QString::number(range.first.row + 1) + u":$" + QString::number(range.last.row + 1);
    const auto endpoint = [](Address at) {
        return u'$' + columnName(at.column) + u'$' + QString::number(at.row + 1);
    };
    const auto first = prefix + endpoint(range.first);
    return range.first == range.last ? first : first + u':' + endpoint(range.last);
}

int FormulaReference::linkIndex() const
{
    bool ok = false;
    const int index = workbook.toInt(&ok);
    return ok && index > 0 && directory.isEmpty() && workbook == QString::number(index) ? index - 1 : -1;
}

QString externalQualifier(QString workbook, const QString &sheet, const QString &directory)
{
    const auto label = directory + u'[' + workbook + u']' + sheet;
    static const QRegularExpression simple(u"^[\\p{L}\\p{N}_][\\p{L}\\p{N}_.]*$"_s);
    return directory.isEmpty() && simple.match(workbook).hasMatch() && (sheet.isEmpty() || simple.match(sheet).hasMatch())
        ? label + u'!' : quote(label);
}

QString rewriteExternalReferences(const QString &formula, const std::function<QString(const FormulaReference &)> &qualifier)
{
    if (!formula.contains(u'['))
        return formula;
    static const QRegularExpression tokens(u"\"(?:[^\"]|\"\")*\"|"_s + SheetQualifier
        + u"|(?<bookOnly>\\[[1-9][0-9]*\\])!"_s, QRegularExpression::CaseInsensitiveOption);
    QString result;
    qsizetype pos = 0;
    auto matches = tokens.globalMatch(formula);
    while (matches.hasNext()) {
        const auto match = matches.next();
        FormulaReference ref;
        applyQualifier(ref, match.hasCaptured(u"sheet") ? match.captured(u"sheet") : match.captured(u"bookOnly"));
        if (ref.workbook.isEmpty())
            continue;
        const auto prefix = qualifier(ref);
        if (prefix.isNull())
            continue;
        result += QStringView(formula).sliced(pos, match.capturedStart() - pos);
        result += prefix;
        pos = match.capturedEnd();
    }
    return pos == 0 ? formula : result + QStringView(formula).sliced(pos);
}

QString expandWorkbookAreas(const QString &formula)
{
    return rewriteWorkbookAreas(formula, [](QStringView prefix, bool columns, int a, int b, bool, bool) {
        const Address first = columns ? Address{0, a} : Address{a, 0};
        const Address last = columns ? Address{MaxRows - 1, b} : Address{b, MaxColumns - 1};
        return prefix + first.name() + u':' + last.name();
    });
}

QString displayWorkbookFormula(const Workbook &book, const QString &formula)
{
    if (book.links.isEmpty() || !formula.contains(u'['))
        return formula;
    return rewriteExternalReferences(formula, [&](const FormulaReference &ref) -> QString {
        const int index = ref.linkIndex();
        if (index < 0 || index >= book.links.size() || book.links.at(index).target.isEmpty())
            return {};
        const auto path = workbookLinkDisplayPath(book.links.at(index).target);
        const auto boundary = path.lastIndexOf(u'/') + 1;
        return externalQualifier(path.sliced(boundary), ref.sheet, path.left(boundary));
    });
}

std::optional<FormulaReference> parseReference(QStringView token)
{
    const auto match = Reference.matchView(token, 0, QRegularExpression::NormalMatch,
                                           QRegularExpression::AnchorAtOffsetMatchOption);
    if (!match.hasMatch() || match.capturedLength() != token.size())
        return std::nullopt;
    const auto reference = matchedReference(match);
    return reference.address.isValid() ? std::optional(reference) : std::nullopt;
}

std::optional<FormulaReferenceSpan> referenceAt(const QString &formula, qsizetype cursor)
{
    std::optional<FormulaReferenceSpan> result;
    std::optional<FormulaReferenceSpan> previous;
    rewriteReferences(formula, [&](ReferenceToken token, qsizetype begin, qsizetype end) {
        if (previous && !previous->last && QStringView(formula).sliced(previous->end, begin - previous->end).trimmed() == u":") {
            previous->last = token.reference;
            previous->end = end;
        } else {
            previous = FormulaReferenceSpan{begin, end, token.reference, {}};
        }
        if (cursor >= previous->start && cursor <= previous->end)
            result = previous;
        return token.raw.toString();
    });
    return result;
}

QString lockFormulaReference(const QString &text, const FormulaReferenceSpan &span)
{
    const bool absoluteColumn = !span.first.absoluteColumn;
    const bool absoluteRow = span.first.absoluteColumn == span.first.absoluteRow;
    return rewriteReferences(text.sliced(span.start, span.end - span.start),
        [&](ReferenceToken token, qsizetype, qsizetype) {
            token.reference.absoluteColumn = absoluteColumn;
            token.reference.absoluteRow = absoluteRow;
            return spelling(token.reference, token.prefix);
        });
}

qsizetype referenceLength(const QString &expression, qsizetype offset)
{
    const auto match = Reference.match(expression, offset, QRegularExpression::NormalMatch,
                                       QRegularExpression::AnchorAtOffsetMatchOption);
    if (!match.hasMatch() || !Address::parse(match.capturedView(u"cell")).isValid())
        return 0;
    return match.capturedLength();
}

QString shiftFormula(const QString &formula, int rows, int columns)
{
    const auto cells = rewriteReferences(formula, [=](ReferenceToken token, qsizetype, qsizetype) {
        auto reference = token.reference;
        if (!reference.absoluteRow)
            reference.address.row += rows;
        if (!reference.absoluteColumn)
            reference.address.column += columns;
        return spelling(reference, token.prefix);
    });
    return rewriteWorkbookAreas(cells, [=](QStringView prefix, bool columnRange, int a, int b, bool absoluteA, bool absoluteB) {
        const auto spelling = [&](int index, bool absolute) {
            const auto shifted = index + (absolute ? 0 : columnRange ? columns : rows);
            if (shifted < 0 || shifted >= (columnRange ? MaxColumns : MaxRows))
                return u"#REF!"_s;
            const auto name = columnRange ? columnName(shifted) : QString::number(shifted + 1);
            return absolute ? u'$' + name : name;
        };
        const auto start = spelling(a, absoluteA);
        const auto end = spelling(b, absoluteB);
        return start == u"#REF!" || end == u"#REF!" ? u"#REF!"_s : prefix + start + u':' + end;
    });
}

QStringList formulaReferences(const QString &formula)
{
    QStringList references;
    qsizetype previous = -1;
    rewriteReferences(formula, [&](ReferenceToken token, qsizetype begin, qsizetype end) {
        const auto reference = token.raw.toString();
        if (previous >= 0 && QStringView(formula).sliced(previous, begin - previous).trimmed() == u":")
            references.last() += u':' + reference;
        else
            references.append(reference);
        previous = end;
        return reference;
    });
    QStringList unique;
    for (const auto &reference : references) {
        if (!unique.contains(reference, Qt::CaseInsensitive))
            unique.append(reference);
    }
    return unique;
}

static void appendFormulaReferences(const Workbook &book, int sheet, const QString &formula,
                                    QList<SheetReference> &references, QSet<int> &visiting,
                                    QSet<QPair<int, int>> &visited)
{
    std::optional<FormulaReferenceSpan> pending;
    const auto append = [&] {
        if (!pending)
            return;
        const auto &first = pending->first;
        const auto &last = pending->last;
        if (!first.workbook.isEmpty() || (last && !last->workbook.isEmpty()))
            return;
        const int target = first.qualified ? book.sheetIndex(first.sheet) : sheet;
        if (target < 0 || (last && last->qualified && book.sheetIndex(last->sheet) != target))
            return;
        const auto a = first.address;
        const auto b = last ? last->address : a;
        references.append({target, {{qMin(a.row, b.row), qMin(a.column, b.column)},
                                    {qMax(a.row, b.row), qMax(a.column, b.column)}}});
    };
    const auto expanded = expandWorkbookAreas(formula);
    rewriteReferences(expanded, [&](ReferenceToken token, qsizetype begin, qsizetype end) {
        if (pending && !pending->last && QStringView(expanded).sliced(pending->end, begin - pending->end).trimmed() == u":") {
            pending->last = token.reference;
            append();
            pending.reset();
        } else {
            append();
            pending = FormulaReferenceSpan{begin, end, token.reference, {}};
        }
        return token.raw.toString();
    });
    append();
    if (book.definedNames.isEmpty() || visiting.size() >= 128)
        return;
    rewriteFormulaNames(expanded, [&](const FormulaNameReference &ref, QStringView) -> QString {
        const int index = book.resolveDefinedName(ref.name, sheet, ref.sheet);
        if (index < 0 || visiting.contains(index))
            return {};
        const auto &entry = book.definedNames.at(index);
        const int context = entry.scope.isEmpty() ? sheet : book.sheetIndex(entry.scope);
        const auto key = qMakePair(index, context);
        if (!visited.contains(key)) {
            visited.insert(key);
            visiting.insert(index);
            appendFormulaReferences(book, context, entry.formula, references, visiting, visited);
            visiting.remove(index);
        }
        return {};
    });

}

QList<SheetReference> resolvedFormulaReferences(const Workbook &book, int sheet, const QString &formula)
{
    QList<SheetReference> references;
    QSet<int> visiting;
    QSet<QPair<int, int>> visited;
    appendFormulaReferences(book, sheet, formula, references, visiting, visited);
    return references;
}

std::optional<SheetReference> resolvedFormulaRange(const Workbook &book, int sheet, const QString &formula)
{
    auto text = formula.trimmed();
    if (text.startsWith(u'='))
        text = text.sliced(1).trimmed();
    QSet<int> visited;
    for (int depth = 0; depth < 128; ++depth) {
        const auto expanded = expandWorkbookAreas(text);
        const auto range = referenceAt(expanded, 0);
        if (range && range->start == 0 && range->end == expanded.size()) {
            const auto matches = resolvedFormulaReferences(book, sheet, expanded);
            return matches.size() == 1 ? std::optional(matches.first()) : std::nullopt;
        }
        const auto ref = formulaNameAt(text, 0);
        if (!ref || ref->length != text.size())
            break;
        const int index = book.resolveDefinedName(ref->name, sheet, ref->sheet);
        if (index < 0 || visited.contains(index))
            break;
        visited.insert(index);
        const auto &entry = book.definedNames.at(index);
        if (!entry.scope.isEmpty())
            sheet = book.sheetIndex(entry.scope);
        text = entry.formula;
    }
    return std::nullopt;
}

QList<ExternalReference> externalFormulaReferences(const QString &formula)
{
    QList<ExternalReference> result;
    if (!formula.contains(u'['))
        return result;
    qsizetype previousEnd = -1;
    bool pending = false;
    const auto expanded = expandWorkbookAreas(formula);
    rewriteReferences(expanded, [&](const ReferenceToken &token, qsizetype begin, qsizetype end) {
        const auto &ref = token.reference;
        if (pending && QStringView(expanded).sliced(previousEnd, begin - previousEnd).trimmed() == u":"
            && (!ref.qualified || (ref.linkIndex() == result.last().link && ref.sheet.compare(result.last().sheet, Qt::CaseInsensitive) == 0))) {
            const auto a = result.last().range.first;
            const auto b = ref.address;
            result.last().range = {{qMin(a.row, b.row), qMin(a.column, b.column)}, {qMax(a.row, b.row), qMax(a.column, b.column)}};
            pending = false;
        } else {
            pending = ref.linkIndex() >= 0;
            if (pending)
                result.append({ref.linkIndex(), ref.sheet, {ref.address, ref.address}});
        }
        previousEnd = end;
        return token.raw.toString();
    });
    return result;
}

QString renameFormulaSheet(const QString &formula, const QString &oldName, const QString &newName)
{
    const auto areas = rewriteWorkbookAreas(formula, [&](QStringView prefix, bool columns, int a, int b,
                                                        bool absoluteA, bool absoluteB) -> QString {
        if (prefix.isEmpty())
            return {};
        FormulaReference ref;
        applyQualifier(ref, prefix.chopped(1).toString());
        if (!ref.workbook.isEmpty() || ref.sheet.compare(oldName, Qt::CaseInsensitive) != 0)
            return {};
        if (newName.isEmpty())
            return u"#REF!"_s;
        return quote(newName) + areaEndpoint(columns, a, absoluteA) + u':' + areaEndpoint(columns, b, absoluteB);
    });
    const auto cells = rewriteReferences(areas, [&](ReferenceToken token, qsizetype, qsizetype) {
        if (!token.reference.qualified || !token.reference.workbook.isEmpty() || token.reference.sheet.compare(oldName, Qt::CaseInsensitive) != 0)
            return token.raw.toString();
        return newName.isEmpty() ? u"#REF!"_s : spelling(token.reference, quote(newName));
    });
    return rewriteFormulaNames(cells, [&](const FormulaNameReference &ref, QStringView) -> QString {
        if (ref.sheet.isEmpty() || ref.sheet.compare(oldName, Qt::CaseInsensitive) != 0)
            return {};
        return newName.isEmpty() ? u"#REF!"_s : quote(newName) + ref.name;
    });
}

QString changeFormulaAxis(const QString &formula, const QString &formulaSheet,
                          const QString &changedSheet, bool rows, int index, int delta)
{
    const auto areas = rewriteWorkbookAreas(formula, [&](QStringView prefix, bool columns, int a, int b,
                                                        bool absoluteA, bool absoluteB) -> QString {
        if (columns == rows)
            return {};
        FormulaReference ref;
        if (!prefix.isEmpty())
            applyQualifier(ref, prefix.chopped(1).toString());
        const auto &target = ref.qualified ? ref.sheet : formulaSheet;
        if (!ref.workbook.isEmpty() || target.compare(changedSheet, Qt::CaseInsensitive) != 0)
            return {};
        const int low = qMin(a, b);
        const int high = qMax(a, b);
        const int limit = columns ? MaxColumns : MaxRows;
        if (delta < 0 && low >= index && high < index - delta)
            return u"#REF!"_s;
        const auto endpoint = [&](int at, bool absolute) {
            if (delta > 0 && at >= index)
                at += delta;
            else if (delta < 0 && at >= index - delta)
                at += delta;
            else if (delta < 0 && at >= index)
                at = at == low ? index : index - 1;
            if (at < 0 || at >= limit)
                return u"#REF!"_s;
            return areaEndpoint(columns, at, absolute);
        };
        const auto first = endpoint(a, absoluteA);
        const auto last = endpoint(b, absoluteB);
        return first == u"#REF!" || last == u"#REF!" ? u"#REF!"_s : prefix + first + u':' + last;
    });
    // On deletion, shrink a range whose endpoint was deleted unless both endpoints were deleted.
    std::optional<ReferenceToken> firstEndpoint;
    qsizetype firstEnd = -1;
    return rewriteReferences(areas, [&](ReferenceToken token, qsizetype begin, qsizetype end) {
        const auto between = firstEnd < 0 ? QStringView{} : QStringView(areas).sliced(firstEnd, begin - firstEnd).trimmed();
        const bool second = firstEndpoint && between == u":";
        const auto &reference = token.reference;
        const QString &target = reference.qualified ? reference.sheet
            : second && firstEndpoint->reference.qualified ? firstEndpoint->reference.sheet : formulaSheet;
        auto next = reference;
        auto &axis = rows ? next.address.row : next.address.column;
        const int previousAxis = axis;
        const bool external = !reference.workbook.isEmpty() || (second && !reference.qualified && !firstEndpoint->reference.workbook.isEmpty());
        if (!external && target.compare(changedSheet, Qt::CaseInsensitive) == 0) {
            if (delta > 0 && axis >= index)
                axis += delta;
            if (delta < 0 && axis >= index - delta)
                axis += delta;
            if (delta < 0 && previousAxis >= index && previousAxis < index - delta) {
                std::optional<FormulaReference> other;
                if (second) {
                    other = firstEndpoint->reference;
                } else {
                    auto rest = QStringView(areas).sliced(end).trimmed();
                    if (rest.startsWith(u':')) {
                        rest = rest.sliced(1).trimmed();
                        other = parseReference(rest.left(referenceLength(rest.toString(), 0)));
                    }
                }
                const int otherAxis = other ? (rows ? other->address.row : other->address.column) : -1;
                if (other && other->workbook.isEmpty() && (!other->qualified || other->sheet.compare(target, Qt::CaseInsensitive) == 0)
                    && (otherAxis < index || otherAxis >= index - delta))
                    axis = otherAxis < index ? index - 1 : index;
                else
                    axis = -1;
            }
        }
        firstEndpoint = token;
        firstEnd = end;
        return axis == previousAxis ? token.raw.toString() : spelling(next, token.prefix);
    });
}

}
