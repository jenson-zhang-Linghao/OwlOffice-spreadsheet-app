#include "formula/FormulaEngine.h"
#include "io/WorkbookReadProgress.h"
#include "formula/References.h"
#include "model/NumberFormat.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

struct FormulaFailure { QString code; bool unsupported = false; };
struct CalculationCancelled {};
struct Node;
using Expr = std::unique_ptr<Node>;

struct Node
{
    enum Kind { Literal, Reference, Range, Name, Unary, Binary, Call };
    Kind kind;
    Value literal;
    FormulaReference first;
    FormulaReference last;
    QString nameSheet;
    QString op;
    std::vector<Expr> args;
};

Expr expression(Node::Kind kind, QString op = {})
{
    auto node = std::make_unique<Node>();
    node->kind = kind;
    node->op = std::move(op);
    return node;
}

class Parser
{
public:
    explicit Parser(const QString &text) : m_text(text) {}

    Expr parse()
    {
        auto result = binary(0);
        skipSpace();
        if (m_pos != m_text.size())
            throw FormulaFailure{u"#VALUE!"_s, true};
        return result;
    }

private:
    void skipSpace()
    {
        while (m_pos < m_text.size() && m_text.at(m_pos).isSpace())
            ++m_pos;
    }

    bool accept(QChar character)
    {
        skipSpace();
        if (m_pos >= m_text.size() || m_text.at(m_pos) != character)
            return false;
        ++m_pos;
        return true;
    }

    QString nextOperator()
    {
        skipSpace();
        const auto pair = m_text.mid(m_pos, 2);
        if (pair == u"<=" || pair == u">=" || pair == u"<>")
            return pair;
        if (m_pos < m_text.size() && QStringView(u"+-*/^&=<>").contains(m_text.at(m_pos)))
            return m_text.mid(m_pos, 1);
        return {};
    }

    static int priority(const QString &op)
    {
        if (op == u"^") return 5;
        if (op == u"*" || op == u"/") return 4;
        if (op == u"+" || op == u"-") return 3;
        if (op == u"&") return 2;
        return 1;
    }

    Expr binary(int minimum)
    {
        if (++m_depth > 128)
            throw FormulaFailure{u"#NUM!"_s, true};
        const auto release = qScopeGuard([this] { --m_depth; });
        auto left = operand();
        for (;;) {
            const auto op = nextOperator();
            const int rank = priority(op);
            if (op.isEmpty() || rank < minimum)
                return left;
            m_pos += op.size();
            auto combined = expression(Node::Binary, op);
            combined->args.push_back(std::move(left));
            combined->args.push_back(binary(rank + 1));
            left = std::move(combined);
            if (++m_operators > 1024)
                throw FormulaFailure{u"#NUM!"_s, true};
        }
    }

    Expr operand()
    {
        skipSpace();
        if (++m_unaryDepth > 128)
            throw FormulaFailure{u"#NUM!"_s, true};
        const auto release = qScopeGuard([this] { --m_unaryDepth; });
        if (accept(u'+') || accept(u'-')) {
            auto node = expression(Node::Unary, m_text.mid(m_pos - 1, 1));
            node->args.push_back(operand());
            return node;
        }
        auto node = primary();
        while (accept(u'%')) {
            auto percent = expression(Node::Unary, u"%"_s);
            percent->args.push_back(std::move(node));
            node = std::move(percent);
            if (++m_operators > 1024)
                throw FormulaFailure{u"#NUM!"_s, true};
        }
        return node;
    }

    std::optional<FormulaReference> reference()
    {
        skipSpace();
        const auto length = referenceLength(m_text, m_pos);
        if (length == 0)
            return std::nullopt;
        const auto first = parseReference(QStringView(m_text).sliced(m_pos, length));
        m_pos += length;
        return first;
    }

    Expr primary()
    {
        if (accept(u'(')) {
            auto node = binary(0);
            if (!accept(u')'))
                throw FormulaFailure{u"#VALUE!"_s};
            return node;
        }
        auto literal = expression(Node::Literal);
        if (accept(u'"')) {
            QString text;
            while (m_pos < m_text.size()) {
                const auto character = m_text.at(m_pos++);
                if (character == u'"') {
                    if (m_pos == m_text.size() || m_text.at(m_pos) != u'"') {
                        literal->literal = Value::string(std::move(text));
                        return literal;
                    }
                    ++m_pos;
                }
                text += character;
            }
            throw FormulaFailure{u"#VALUE!"_s};
        }
        static const QRegularExpression errors(u"#(?:REF!|DIV/0!|VALUE!|N/A|NAME\\?|NUM!|NULL!|SPILL!|CALC!|CIRC!)"_s,
                                               QRegularExpression::CaseInsensitiveOption);
        const auto error = match(errors);
        if (error.hasMatch()) {
            m_pos = error.capturedEnd();
            const auto code = error.captured().toUpper();
            if (code == u"#REF!" && accept(u':')) {
                if (!reference()) {
                    const auto endpoint = match(errors);
                    if (endpoint.hasMatch())
                        m_pos = endpoint.capturedEnd();
                }
            }
            literal->literal = Value::error(code);
            return literal;
        }
        const auto first = reference();
        if (first) {
            auto node = expression(Node::Reference);
            node->first = *first;
            if (accept(u':')) {
                const auto last = reference();
                if (!last) {
                    if (QStringView(m_text).sliced(m_pos).startsWith(u"#REF!"))
                        throw FormulaFailure{u"#REF!"_s};
                    throw FormulaFailure{u"#VALUE!"_s, true};
                }
                node->kind = Node::Range;
                node->last = *last;
            }
            return node;
        }

        static const QRegularExpression numbers(u"(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)(?:[Ee][+-]?[0-9]+)?"_s);
        const auto number = match(numbers);
        if (number.hasMatch()) {
            m_pos = number.capturedEnd();
            literal->literal = Value::numeric(number.capturedView().toDouble());
            return literal;
        }
        const auto word = formulaNameAt(m_text, m_pos);
        if (!word)
            throw FormulaFailure{u"#VALUE!"_s, m_pos < m_text.size()};
        m_pos += word->length;
        QString name = word->name.toUpper();
        if (!word->sheet.isEmpty() || !accept(u'(')) {
            if (word->sheet.isEmpty() && (name == u"TRUE" || name == u"FALSE")) {
                literal->literal = Value::boolean(name == u"TRUE");
                return literal;
            }
            auto node = expression(Node::Name, std::move(name));
            node->nameSheet = word->sheet;
            return node;
        }
        while (name.startsWith(u"_XLFN.") || name.startsWith(u"_XLWS."))
            name.remove(0, 6);
        auto node = expression(Node::Call, std::move(name));
        if (!accept(u')')) {
            do {
                skipSpace();
                if (node->args.size() == 255)
                    throw FormulaFailure{u"#VALUE!"_s, true};
                if (m_pos < m_text.size() && QStringView(u",;)").contains(m_text.at(m_pos)))
                    node->args.push_back(expression(Node::Literal));
                else
                    node->args.push_back(binary(0));
            } while (accept(u',') || accept(u';'));
            if (!accept(u')'))
                throw FormulaFailure{u"#VALUE!"_s};
        }
        return node;
    }

    QRegularExpressionMatch match(const QRegularExpression &pattern) const
    {
        return pattern.match(m_text, m_pos, QRegularExpression::NormalMatch,
                             QRegularExpression::AnchorAtOffsetMatchOption);
    }

    const QString &m_text;
    qsizetype m_pos = 0;
    int m_depth = 0;
    int m_unaryDepth = 0;
    int m_operators = 0;
};

void throwIfError(const Value &value)
{
    if (value.type == Value::Error)
        throw FormulaFailure{value.text};
}

double numberOf(const Value &value)
{
    throwIfError(value);
    if (value.type != Value::Text)
        return value.number;
    bool ok = false;
    const double number = value.text.toDouble(&ok);
    if (!ok || !std::isfinite(number))
        throw FormulaFailure{u"#VALUE!"_s};
    return number;
}

bool truth(const Value &value)
{
    if (value.type == Value::Text) {
        if (value.text.compare(u"TRUE", Qt::CaseInsensitive) == 0)
            return true;
        if (value.text.compare(u"FALSE", Qt::CaseInsensitive) == 0)
            return false;
    }
    return numberOf(value) != 0;
}

int compare(Value a, Value b)
{
    throwIfError(a);
    throwIfError(b);
    if (a.type == Value::Blank)
        a.type = b.type;
    if (b.type == Value::Blank)
        b.type = a.type;
    if (a.type == b.type) {
        if (a.type == Value::Text)
            return a.text.compare(b.text, Qt::CaseInsensitive);
        return a.number < b.number ? -1 : a.number > b.number ? 1 : 0;
    }
    return a.type < b.type ? -1 : 1;
}

QRegularExpression lookupPattern(const QString &text)
{
    QString pattern = u"\\A"_s;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text.at(i);
        if (c == u'~' && i + 1 < text.size() && QStringView(u"~?*").contains(text.at(i + 1)))
            pattern += QRegularExpression::escape(text.mid(++i, 1));
        else if (c == u'*' || c == u'?')
            pattern += c == u'*' ? u".*"_s : u"."_s;
        else
            pattern += QRegularExpression::escape(QString(c));
    }
    return QRegularExpression(pattern + u"\\z"_s,
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
}

class Evaluator
{
public:
    explicit Evaluator(const Workbook &book, bool reliableOnly = false, const FormulaResults *cached = nullptr,
                       QList<QSet<CellKey>> *cacheFallbacks = nullptr)
        : m_book(book), m_cached(cached), m_cacheFallbacks(cacheFallbacks),
          m_results(book.sheets.size()), m_visiting(book.sheets.size()),
          m_unreliable(reliableOnly ? book.sheets.size() : 0) {}

    FormulaResults run(int sheet = -1, std::stop_token stop = {}, WorkbookReadProgress *progress = nullptr)
    {
        m_stop = stop;
        const int first = sheet < 0 ? 0 : sheet;
        const int end = sheet < 0 ? int(m_book.sheets.size()) : sheet + 1;
        qint64 total = 0;
        if (progress) {
            progress->begin(WorkbookReadStage::CalculateFormulas);
            for (int index = first; index < end; ++index)
                total += m_book.sheets.at(index).cells().size();
        }
        qint64 scanned = 0;
        try {
            for (int index = first; index < end; ++index) {
                const auto &cells = m_book.sheets.at(index).cells();
                for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
                    if (stop.stop_requested())
                        return {};
                    if (progress && (++scanned % 1024 == 0))
                        progress->report(scanned, total);
                    if (!it.value().formula.isEmpty()) {
                        m_steps = 0;
                        value(index, Address::fromKey(it.key()), it.value());
                    }
                }
            }
        } catch (const CalculationCancelled &) {
            return {};
        }
        for (int index = 0; index < m_unreliable.size(); ++index) {
            for (const auto address : std::as_const(m_unreliable).at(index))
                m_results[index].remove(address);
        }
        return std::move(m_results);
    }

    Value expression(int sheet, const QString &formula)
    {
        try {
            auto expression = formula.trimmed();
            if (expression.startsWith(u'='))
                expression.remove(0, 1);
            return evaluate(sheet, *Parser(expandWorkbookAreas(expression)).parse());
        } catch (const FormulaFailure &failure) {
            return Value::error(failure.code);
        }
    }

private:
    bool stepLimitReached()
    {
        ++m_steps;
        if ((m_steps & 1023) == 0 && m_stop.stop_requested())
            throw CalculationCancelled{};
        return m_steps > 2'000'000;
    }

    Value value(int sheet, Address address, const Cell &cell)
    {
        if (cell.formula.isEmpty())
            return cell.value;
        if (m_cached && sheet < m_cached->size()) {
            const auto &known = m_cached->at(sheet);
            const auto hit = known.constFind(address.key());
            if (hit != known.cend())
                return hit.value();
        }
        auto &results = m_results[sheet];
        const auto cached = results.constFind(address.key());
        if (cached != results.cend()) {
            if (!m_unreliable.isEmpty())
                m_dependsOnUnreliable |= m_unreliable.at(sheet).contains(address.key());
            return cached.value();
        }
        auto &visiting = m_visiting[sheet];
        if (visiting.contains(address.key()) || m_depth >= 256) {
            m_dependsOnUnreliable = true;
            return Value::error(visiting.contains(address.key()) ? u"#CIRC!"_s : u"#NUM!"_s);
        }
        const bool parentUnreliable = std::exchange(m_dependsOnUnreliable, false);
        auto callerNames = std::exchange(m_visitingNames, {});
        const auto restoreNames = qScopeGuard([&] { m_visitingNames = std::move(callerNames); });
        ++m_depth;
        visiting.insert(address.key());
        const auto release = qScopeGuard([&] { visiting.remove(address.key()); --m_depth; });
        Value result;
        try {
            const auto formula = expandWorkbookAreas(cell.formula);
            result = evaluate(sheet, *Parser(formula).parse());
            if (result.type == Value::Blank)
                result = Value::numeric(0);
        } catch (const FormulaFailure &failure) {
            m_dependsOnUnreliable |= failure.unsupported;
            const bool useCache = failure.unsupported && cell.savedResult.type != Value::Blank;
            if (useCache && m_cacheFallbacks)
                (*m_cacheFallbacks)[sheet].insert(address.key());
            result = useCache ? cell.savedResult : Value::error(failure.code);
        }
        if (m_dependsOnUnreliable && !m_unreliable.isEmpty())
            m_unreliable[sheet].insert(address.key());
        m_dependsOnUnreliable |= parentUnreliable;
        results.insert(address.key(), result);
        return result;
    }

    struct ReferenceSheet
    {
        int local = -1;
        const LinkedSheet *external = nullptr;
        bool operator==(const ReferenceSheet &) const = default;
    };

    ReferenceSheet referenceSheet(int sheet, const FormulaReference &ref) const
    {
        if (!ref.workbook.isEmpty()) {
            const int index = ref.linkIndex();
            if (index < 0 || index >= m_book.links.size())
                throw FormulaFailure{u"#REF!"_s, true};
            const auto &link = m_book.links.at(index);
            const auto *target = link.sheet(ref.sheet);
            if (!target) {
                const bool refreshed = std::ranges::any_of(link.sheets, &LinkedSheet::complete);
                throw FormulaFailure{u"#REF!"_s, !refreshed};
            }
            return {-1, target};
        }
        const int index = ref.qualified ? m_book.sheetIndex(ref.sheet) : sheet;
        if (index < 0)
            throw FormulaFailure{u"#REF!"_s};
        return {index, nullptr};
    }

    Value referenceValue(ReferenceSheet sheet, Address at)
    {
        if (!sheet.external)
            return value(sheet.local, at, m_book.sheets.at(sheet.local).cell(at));
        const auto it = sheet.external->cells.constFind(at.key());
        if (it != sheet.external->cells.cend())
            return it.value();
        if (!sheet.external->complete)
            throw FormulaFailure{u"#REF!"_s, true};
        return {};
    }

    template<typename Use>
    decltype(auto) withName(int sheet, const Node &node, Use use)
    {
        if (!node.nameSheet.isEmpty() && m_book.sheetIndex(node.nameSheet) < 0)
            throw FormulaFailure{u"#REF!"_s};
        const int index = m_book.resolveDefinedName(node.op, sheet, node.nameSheet);
        if (index < 0)
            throw FormulaFailure{u"#NAME?"_s};
        if (m_visitingNames.contains(index) || m_visitingNames.size() >= 128)
            throw FormulaFailure{u"#CIRC!"_s};
        m_visitingNames.insert(index);
        const auto release = qScopeGuard([&] { m_visitingNames.remove(index); });
        const auto &entry = m_book.definedNames.at(index);
        const auto source = expandWorkbookAreas(entry.formula);
        const auto formula = Parser(source).parse();
        const int context = entry.scope.isEmpty() ? sheet : m_book.sheetIndex(entry.scope);
        return use(context, *formula);
    }

    std::pair<ReferenceSheet, Range> referenceRange(int sheet, const Node &node)
    {
        if (node.kind == Node::Name) {
            return withName(sheet, node, [&](int context, const Node &target) {
                return referenceRange(context, target);
            });
        }
        if (node.kind != Node::Range && node.kind != Node::Reference) {
            if (node.kind == Node::Literal)
                throwIfError(node.literal);
            throw FormulaFailure{u"#VALUE!"_s, true};
        }
        const auto target = referenceSheet(sheet, node.first);
        const auto a = node.first.address;
        if (node.kind == Node::Reference)
            return {target, {a, a}};
        if (node.last.qualified && referenceSheet(sheet, node.last) != target)
            throw FormulaFailure{u"#REF!"_s};
        const auto b = node.last.address;
        return {target, {{qMin(a.row, b.row), qMin(a.column, b.column)},
                         {qMax(a.row, b.row), qMax(a.column, b.column)}}};
    }

    Value evaluate(int sheet, const Node &node)
    {
        if (stepLimitReached())
            throw FormulaFailure{u"#NUM!"_s};
        switch (node.kind) {
        case Node::Literal: return node.literal;
        case Node::Name:
            return withName(sheet, node, [&](int context, const Node &target) {
                return evaluate(context, target);
            });
        case Node::Reference:
        case Node::Range: {
            return referenceValue(referenceSheet(sheet, node.first), node.first.address);
        }
        case Node::Unary: {
            const double n = numberOf(evaluate(sheet, *node.args.front()));
            if (node.op == u"%") return Value::numeric(n / 100);
            return Value::numeric(node.op == u"-" ? -n : n);
        }
        case Node::Binary: return binaryValue(sheet, node);
        case Node::Call: return call(sheet, node);
        }
        return {};
    }

    Value binaryValue(int sheet, const Node &node)
    {
        const auto left = evaluate(sheet, *node.args[0]);
        const auto right = evaluate(sheet, *node.args[1]);
        const auto &op = node.op;
        if (op == u"&") {
            throwIfError(left);
            throwIfError(right);
            const auto joined = left.display() + right.display();
            return joined.size() <= MaxCellText ? Value::string(joined) : Value::error(u"#VALUE!"_s);
        }
        if (QStringView(u"=<>").contains(op.front())) {
            const int order = compare(left, right);
            if (op == u"=") return Value::boolean(order == 0);
            if (op == u"<>") return Value::boolean(order != 0);
            if (op == u"<") return Value::boolean(order < 0);
            if (op == u">") return Value::boolean(order > 0);
            if (op == u"<=") return Value::boolean(order <= 0);
            return Value::boolean(order >= 0);
        }
        const auto a = numberOf(left);
        const auto b = numberOf(right);
        if (op == u"+") return Value::numeric(a + b);
        if (op == u"-") return Value::numeric(a - b);
        if (op == u"*") return Value::numeric(a * b);
        if (op == u"^") return Value::numeric(std::pow(a, b));
        return b == 0 ? Value::error(u"#DIV/0!"_s) : Value::numeric(a / b);
    }

    template<typename Fn>
    void collect(int sheet, const Node &node, const Fn &visit)
    {
        if (node.kind == Node::Name) {
            withName(sheet, node, [&](int context, const Node &target) {
                collect(context, target, visit);
            });
            return;
        }
        if (node.kind != Node::Range) {
            visit(evaluate(sheet, node), node.kind == Node::Reference);
            return;
        }
        const auto [target, bounds] = referenceRange(sheet, node);
        if (target.external) {
            qint64 cached = 0;
            forEachCell(target.external->cells, bounds, [&](Address, const Value &item) {
                if (stepLimitReached())
                    throw FormulaFailure{u"#NUM!"_s};
                ++cached;
                visit(item, true);
            });
            if (!target.external->complete && cached < bounds.size())
                throw FormulaFailure{u"#REF!"_s, true};
            return;
        }
        forEachCell(m_book.sheets.at(target.local), bounds, [&](Address address, const Cell &cell) {
            if (stepLimitReached())
                throw FormulaFailure{u"#NUM!"_s};
            visit(value(target.local, address, cell), true);
        });
    }

    Value aggregate(int sheet, const Node &node)
    {
        const auto &op = node.op;
        double sum = 0;
        double low = 0;
        double high = 0;
        int count = 0;
        int nonBlank = 0;
        for (const auto &arg : node.args) {
            collect(sheet, *arg, [&](const Value &value, bool fromCell) {
                if (value.type != Value::Blank)
                    ++nonBlank;
                if (op == u"COUNTA" || value.type == Value::Blank)
                    return;
                if (op == u"COUNT" && value.type == Value::Error)
                    return;
                throwIfError(value);
                if (fromCell && value.type != Value::Number)
                    return;
                bool ok = true;
                double number = value.number;
                if (value.type == Value::Text) {
                    number = value.text.toDouble(&ok);
                    if (!ok && op == u"COUNT")
                        return;
                    if (!ok || !std::isfinite(number))
                        throw FormulaFailure{u"#VALUE!"_s};
                }
                sum += number;
                low = count ? qMin(low, number) : number;
                high = count ? qMax(high, number) : number;
                ++count;
            });
        }
        if (op == u"COUNT") return Value::numeric(count);
        if (op == u"COUNTA") return Value::numeric(nonBlank);
        if (op == u"MIN") return Value::numeric(low);
        if (op == u"MAX") return Value::numeric(high);
        if (op == u"AVERAGE") return count ? Value::numeric(sum / count) : Value::error(u"#DIV/0!"_s);
        return Value::numeric(sum);
    }

    template<class Arg>
    Value financialFunction(const Node &node, Arg arg)
    {
        const auto count = node.args.size();
        const auto rate = numberOf(arg(0));
        const auto periods = numberOf(arg(1));
        const auto amount = numberOf(arg(2));
        const auto balance = count > 3 ? numberOf(arg(3)) : 0;
        const bool beginning = count > 4 && truth(arg(4));
        if (rate <= -1)
            return Value::error(u"#NUM!"_s);
        const auto growth = std::expm1(periods * std::log1p(rate));
        const auto factor = 1 + growth;
        const auto annuity = (rate == 0 ? periods : growth / rate) * (beginning ? 1 + rate : 1);
        if (node.op == u"PMT")
            return annuity == 0 ? Value::error(u"#DIV/0!"_s) : Value::numeric(-(amount * factor + balance) / annuity);
        if (node.op == u"PV")
            return factor == 0 ? Value::error(u"#DIV/0!"_s) : Value::numeric(-(amount * annuity + balance) / factor);
        return Value::numeric(-(balance * factor + amount * annuity));
    }

    template<class Arg>
    Value dateFunction(const Node &node, Arg arg)
    {
        const bool date1904 = m_book.date1904;
        const auto &op = node.op;
        const auto maximum = *excelDateSerial(QDate(9999, 12, 31), date1904);
        if (op == u"TODAY")
            return Value::numeric(*excelDateSerial(QDate::currentDate(), date1904));
        if (op == u"DATE") {
            auto year = std::trunc(numberOf(arg(0)));
            const auto month = std::trunc(numberOf(arg(1)));
            const auto day = std::trunc(numberOf(arg(2)));
            if (year < 0 || year > 9999 || std::abs(month) > 120'000 || std::abs(day) > 3'700'000)
                return Value::error(u"#NUM!"_s);
            if (year < 1900)
                year += 1900;
            const auto first = QDate(int(year), 1, 1).addMonths(int(month) - 1);
            const auto firstSerial = excelDateSerial(first, date1904);
            if (!firstSerial)
                return Value::error(u"#NUM!"_s);
            const auto serial = *firstSerial + day - 1;
            return serial >= 0 && serial <= maximum ? Value::numeric(serial) : Value::error(u"#NUM!"_s);
        }
        const auto item = arg(0);
        const auto parsed = item.type == Value::Text ? QDate::fromString(item.text, Qt::ISODate) : QDate{};
        const auto serial = std::floor(parsed.isValid() ? *excelDateSerial(parsed, date1904) : numberOf(item));
        if (serial < 0 || serial > maximum)
            return Value::error(u"#NUM!"_s);
        if (!date1904 && (serial == 0 || serial == 60)) {
            if (op == u"YEAR") return Value::numeric(1900);
            if (op == u"MONTH") return Value::numeric(serial == 60 ? 2 : 1);
            return Value::numeric(serial == 60 ? 29 : 0);
        }
        const auto epoch = date1904 ? QDate(1904, 1, 1) : QDate(1899, 12, 31);
        const auto date = epoch.addDays(qint64(serial) - (!date1904 && serial > 60 ? 1 : 0));
        return Value::numeric(op == u"YEAR" ? date.year() : op == u"MONTH" ? date.month() : date.day());
    }

    template<class Arg>
    Value lookupFunction(int sheet, const Node &node, Arg arg)
    {
        const auto count = node.args.size();
        const bool index = node.op == u"INDEX";
        const bool verticalLookup = node.op == u"VLOOKUP";
        const auto &source = *node.args[index ? 0 : 1];
        const auto [target, range] = referenceRange(sheet, source);
        const int rows = range.last.row - range.first.row + 1;
        const int columns = range.last.column - range.first.column + 1;
        const auto at = [&](int row, int column) {
            const Address cell{range.first.row + row, range.first.column + column};
            if (stepLimitReached())
                throw FormulaFailure{u"#NUM!"_s};
            return referenceValue(target, cell);
        };
        if (index) {
            const auto position = std::trunc(numberOf(arg(1)));
            const auto row = rows == 1 && count == 2 ? 1 : position;
            const auto column = count == 3 ? std::trunc(numberOf(arg(2))) : rows == 1 ? position : 1;
            if (row == 0 || column == 0)
                throw FormulaFailure{u"#VALUE!"_s, true};
            if (row < 1 || row > rows || column < 1 || column > columns)
                return Value::error(u"#REF!"_s);
            return at(int(row) - 1, int(column) - 1);
        }
        const auto needle = arg(0);
        throwIfError(needle);
        if (!verticalLookup && rows != 1 && columns != 1)
            return Value::error(u"#N/A"_s);
        const auto column = verticalLookup ? std::trunc(numberOf(arg(2))) : 1;
        if (column < 1)
            return Value::error(u"#VALUE!"_s);
        if (column > columns)
            return Value::error(u"#REF!"_s);
        const auto mode = verticalLookup ? double(count == 3 || truth(arg(3))) : count == 2 ? 1 : numberOf(arg(2));
        const bool horizontal = !verticalLookup && rows == 1;
        const int length = horizontal ? columns : rows;
        const bool wildcard = mode == 0 && needle.type == Value::Text
            && (needle.text.contains(u'*') || needle.text.contains(u'?') || needle.text.contains(u'~'));
        const auto pattern = wildcard ? lookupPattern(needle.text) : QRegularExpression{};
        const auto resultAt = [&](int offset) {
            return verticalLookup ? at(offset, int(column) - 1) : Value::numeric(offset + 1);
        };
        int best = -1;
        Value bestValue;
        for (int offset = 0; offset < length; ++offset) {
            const auto item = horizontal ? at(0, offset) : at(offset, 0);
            if (item.type != needle.type)
                continue;
            const int order = compare(item, needle);
            if (mode == 0) {
                const bool match = wildcard ? pattern.match(item.display()).hasMatch() : order == 0;
                if (match)
                    return resultAt(offset);
            } else if (item.type != Value::Blank && (mode > 0 ? order <= 0 : order >= 0)
                       && (best < 0 || (mode > 0 ? compare(item, bestValue) >= 0 : compare(item, bestValue) <= 0))) {
                best = offset;
                bestValue = item;
            }
        }
        return best < 0 ? Value::error(u"#N/A"_s) : resultAt(best);
    }

    Value call(int sheet, const Node &node)
    {
        const auto &op = node.op;
        const auto count = node.args.size();
        const auto arg = [&](size_t i) {
            if (i >= count)
                throw FormulaFailure{u"#VALUE!"_s};
            return evaluate(sheet, *node.args[i]);
        };
        if (op == u"SUM" || op == u"AVERAGE" || op == u"MIN" || op == u"MAX"
            || op == u"COUNT" || op == u"COUNTA")
            return aggregate(sheet, node);
        if (op == u"PMT" || op == u"PV" || op == u"FV")
            return count >= 3 && count <= 5 ? financialFunction(node, arg) : Value::error(u"#VALUE!"_s);
        if (op == u"TODAY" || op == u"DATE" || op == u"YEAR" || op == u"MONTH" || op == u"DAY") {
            const size_t expected = op == u"TODAY" ? 0 : op == u"DATE" ? 3 : 1;
            return count == expected ? dateFunction(node, arg) : Value::error(u"#VALUE!"_s);
        }
        if (op == u"INDEX" || op == u"MATCH" || op == u"VLOOKUP") {
            const size_t required = op == u"VLOOKUP" ? 3 : 2;
            return count >= required && count <= required + 1 ? lookupFunction(sheet, node, arg) : Value::error(u"#VALUE!"_s);
        }
        if (op == u"IF" && count >= 2 && count <= 3)
            return truth(arg(0)) ? arg(1) : count == 3 ? arg(2) : Value::boolean(false);
        if (op == u"IFERROR" && count == 2) {
            try {
                const auto result = arg(0);
                if (result.type != Value::Error || result.text == u"#CIRC!")
                    return result;
            } catch (const FormulaFailure &failure) {
                if (failure.unsupported || failure.code == u"#CIRC!")
                    throw;
            }
            return arg(1);
        }
        if ((op == u"TRUE" || op == u"FALSE") && !count)
            return Value::boolean(op == u"TRUE");
        if ((op == u"AND" || op == u"OR") && count) {
            bool result = op == u"AND";
            bool found = false;
            for (const auto &item : node.args) {
                collect(sheet, *item, [&](const Value &itemValue, bool fromCell) {
                    if (fromCell && (itemValue.type == Value::Text || itemValue.type == Value::Blank))
                        return;
                    const bool test = truth(itemValue);
                    result = op == u"AND" ? result && test : result || test;
                    found = true;
                });
            }
            return found ? Value::boolean(result) : Value::error(u"#VALUE!"_s);
        }
        if (op == u"NOT" && count == 1)
            return Value::boolean(!truth(arg(0)));
        if ((op == u"ABS" || op == u"SQRT" || op == u"INT") && count == 1) {
            const auto n = numberOf(arg(0));
            if (op == u"ABS") return Value::numeric(std::abs(n));
            if (op == u"INT") return Value::numeric(std::floor(n));
            return Value::numeric(std::sqrt(n));
        }
        if (op == u"ROUND" && count == 2) {
            const auto places = std::trunc(numberOf(arg(1)));
            const auto n = numberOf(arg(0));
            if (places > 308) return Value::numeric(n);
            if (places < -308) return Value::numeric(0);
            const auto factor = std::pow(10, places);
            const auto scaled = n * factor;
            if (!std::isfinite(scaled))
                return Value::numeric(n);
            const auto magnitude = std::nextafter(std::abs(scaled), INFINITY);
            return Value::numeric(std::copysign(std::round(magnitude), n) / factor);
        }
        if ((op == u"CONCAT" || op == u"CONCATENATE") && count) {
            QString text;
            for (const auto &item : node.args) {
                collect(sheet, *item, [&](const Value &part, bool) {
                    throwIfError(part);
                    text += part.display();
                    if (text.size() > MaxCellText)
                        throw FormulaFailure{u"#VALUE!"_s};
                });
            }
            return Value::string(text);
        }
        if ((op == u"LEN" || op == u"UPPER" || op == u"LOWER") && count == 1) {
            const auto item = arg(0);
            throwIfError(item);
            const auto text = item.display();
            if (op == u"LEN") return Value::numeric(text.toUcs4().size());
            return Value::string(op == u"UPPER" ? text.toUpper() : text.toLower());
        }
        if ((op == u"LEFT" || op == u"RIGHT") && count >= 1 && count <= 2) {
            const auto item = arg(0);
            throwIfError(item);
            const auto codePoints = item.display().toUcs4();
            const double length = count == 2 ? numberOf(arg(1)) : 1;
            if (length < 0)
                return Value::error(u"#VALUE!"_s);
            const auto size = qsizetype(qMin(double(codePoints.size()), length));
            const auto start = op == u"LEFT" ? 0 : codePoints.size() - size;
            std::u32string text;
            text.reserve(size);
            for (auto i = start; i < start + size; ++i)
                text.push_back(char32_t(codePoints.at(i)));
            return Value::string(QString::fromStdU32String(text));
        }
        throw FormulaFailure{u"#NAME?"_s, true};
    }

    const Workbook &m_book;
    const FormulaResults *m_cached;
    QList<QSet<CellKey>> *m_cacheFallbacks;
    FormulaResults m_results;
    QList<QSet<CellKey>> m_visiting;
    QSet<int> m_visitingNames;
    QList<QSet<CellKey>> m_unreliable;
    bool m_dependsOnUnreliable = false;
    int m_depth = 0;
    int m_steps = 0;
    std::stop_token m_stop;
};

}

FormulaResults calculate(const Workbook &book, std::stop_token stop, WorkbookReadProgress *progress)
{
    return Evaluator(book).run(-1, stop, progress);
}

Value calculateExpression(const Workbook &book, int sheet, const QString &formula, const FormulaResults *cached)
{
    return Evaluator(book, false, cached).expression(sheet, formula);
}

bool canParseFormula(QStringView formula)
{
    try {
        Parser(expandWorkbookAreas(formula.toString())).parse();
        return true;
    } catch (const FormulaFailure &) {
        return false;
    }
}

FormulaResults calculateReliable(const Workbook &book)
{
    return Evaluator(book, true).run();
}

QList<QSet<CellKey>> cachedFormulaCells(const Workbook &book)
{
    QList<QSet<CellKey>> fallback(book.sheets.size());
    if (std::ranges::any_of(book.sheets, [](const Sheet &sheet) {
        return std::ranges::any_of(sheet.cells(), [](const Cell &cell) {
            return !cell.formula.isEmpty() && cell.savedResult.type != Value::Blank;
        });
    })) {
        Evaluator(book, false, nullptr, &fallback).run();
    }
    return fallback;
}

FormulaResults calculateSheet(const Workbook &book, int sheet, const FormulaResults &previous)
{
    if (sheet < 0 || sheet >= book.sheets.size() || previous.size() != book.sheets.size())
        return calculate(book);
    auto results = Evaluator(book).run(sheet);
    for (int index = 0; index < results.size(); ++index) {
        if (index == sheet)
            continue;
        auto merged = previous.at(index);
        for (auto it = results.at(index).cbegin(); it != results.at(index).cend(); ++it)
            merged.insert(it.key(), it.value());
        results[index] = std::move(merged);
    }
    return results;
}

QString suggestedFormulaNumberFormat(const QString &formula)
{
    const auto text = QStringView(formula).trimmed();
    if (!text.startsWith(u"DATE", Qt::CaseInsensitive) && !text.startsWith(u"TODAY", Qt::CaseInsensitive))
        return {};
    try {
        const auto parsed = Parser(formula).parse();
        if (parsed->kind == Node::Call && (parsed->op == u"DATE" || parsed->op == u"TODAY"))
            return u"yyyy-mm-dd"_s;
    } catch (const FormulaFailure &) {
        // Let the evaluator report the error when the cell is calculated.
    }
    return {};
}

Value calculatedValue(const Cell &cell, const FormulaResults &results, int sheet, Address address)
{
    if (cell.formula.isEmpty())
        return cell.value;
    return sheet >= 0 && sheet < results.size() ? results.at(sheet).value(address.key(), cell.savedResult)
                                                : cell.savedResult;
}

}
