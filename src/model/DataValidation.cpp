#include "model/DataValidation.h"
#include "formula/References.h"
#include "model/HomeFormats.h"

#include <cmath>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

QString relativeFormula(QString text, Range origin, Address address)
{
    if (!text.startsWith(u'='))
        text.prepend(u'=');
    return shiftFormula(text, address.row - origin.first.row, address.column - origin.first.column);
}

}

const DataValidation *validationAt(const Sheet &sheet, Address address)
{
    for (const auto &rule : sheet.validations) {
        if (rule.range.contains(address))
            return &rule;
    }
    return nullptr;
}

QList<DataValidation> validationsOutside(const QList<DataValidation> &rules, Range removed)
{
    QList<DataValidation> remaining;
    for (const auto &rule : rules) {
        for (const auto &piece : subtractRange(rule.range, removed)) {
            auto copy = rule;
            copy.range = piece;
            const auto offset = [&](const QString &text) {
                return text.isEmpty() ? text : relativeFormula(text, rule.range, piece.first).sliced(1);
            };
            copy.first = offset(copy.first);
            copy.second = offset(copy.second);
            remaining.append(std::move(copy));
        }
    }
    return remaining;
}

std::optional<QStringList> validationOptions(const Workbook &book, const FormulaResults &results, int sheet,
                                             const DataValidation &rule, Address address)
{
    const auto formula = relativeFormula(rule.first, rule.range, address);
    if (formula.size() >= 3 && formula.at(1) == u'"' && formula.endsWith(u'"'))
        return formula.sliced(2, formula.size() - 3).replace(u"\"\""_s, u"\""_s).split(u',');
    const auto targetRange = resolvedFormulaRange(book, sheet, formula);
    if (!targetRange || targetRange->range.size() > 10'000)
        return std::nullopt;
    const auto &[index, range] = *targetRange;
    const auto &target = book.sheets.at(index);
    QStringList values;
    for (int row = range.first.row; row <= range.last.row; ++row) {
        for (int column = range.first.column; column <= range.last.column; ++column) {
            const Address item{row, column};
            const auto value = calculatedValue(target.cell(item), results, index, item);
            if (value.type != Value::Blank && value.type != Value::Error)
                values.append(value.display());
        }
    }
    values.removeDuplicates();
    return values;
}

bool validCellValue(const Workbook &book, const FormulaResults &results, int sheet, const DataValidation &rule,
                    Address address, const Value &value)
{
    if (rule.type == u"none" || (rule.allowBlank && value.type == Value::Blank))
        return true;
    if (value.type == Value::Error)
        return false;
    if (rule.type == u"list") {
        const auto options = validationOptions(book, results, sheet, rule, address);
        return !options || options->contains(value.display(), Qt::CaseInsensitive);
    }
    const auto evaluate = [&](const QString &formula) {
        bool numeric = false;
        const auto literal = formula.toDouble(&numeric);
        return numeric ? Value::numeric(literal) : calculateExpression(book, sheet, relativeFormula(formula, rule.range, address), &results);
    };
    const auto lower = evaluate(rule.first);
    if (rule.type == u"custom")
        return (lower.type == Value::Number || lower.type == Value::Boolean) && lower.number != 0;
    if (value.type == Value::Blank || (rule.type != u"textLength" && value.type != Value::Number))
        return false;
    const double number = rule.type == u"textLength" ? double(value.display().size()) : value.number;
    if (rule.type == u"whole" && std::trunc(number) != number)
        return false;
    if (lower.type != Value::Number)
        return true;
    if (rule.operation == u"equal") return number == lower.number;
    if (rule.operation == u"notEqual") return number != lower.number;
    if (rule.operation == u"greaterThan") return number > lower.number;
    if (rule.operation == u"greaterThanOrEqual") return number >= lower.number;
    if (rule.operation == u"lessThan") return number < lower.number;
    if (rule.operation == u"lessThanOrEqual") return number <= lower.number;
    const auto upper = evaluate(rule.second);
    if (upper.type != Value::Number)
        return true;
    const bool between = number >= lower.number && number <= upper.number;
    return rule.operation == u"notBetween" ? !between : between;
}

}
