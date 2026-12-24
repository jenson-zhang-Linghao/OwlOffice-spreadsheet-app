#include "io/xls/XlsFormula.h"
#include "io/xls/XlsRecords.h"

#include <QHash>
#include <array>
#include <cmath>

using namespace Qt::StringLiterals;

namespace hump::xls {
namespace {

struct Function
{
    QStringView name;
    int arguments = -1; // Encoded by the variable-argument token.
};

const QHash<int, Function> Functions{
    {0,{u"COUNT"}}, {1,{u"IF"}}, {2,{u"ISNA",1}}, {3,{u"ISERROR",1}},
    {4,{u"SUM"}}, {5,{u"AVERAGE"}}, {6,{u"MIN"}}, {7,{u"MAX"}},
    {11,{u"NPV"}}, {12,{u"STDEV"}}, {15,{u"SIN",1}}, {16,{u"COS",1}},
    {17,{u"TAN",1}}, {18,{u"ATAN",1}}, {19,{u"PI",0}}, {20,{u"SQRT",1}},
    {21,{u"EXP",1}}, {22,{u"LN",1}}, {23,{u"LOG10",1}}, {24,{u"ABS",1}},
    {25,{u"INT",1}}, {27,{u"ROUND",2}}, {29,{u"INDEX"}}, {31,{u"MID",3}},
    {32,{u"LEN",1}}, {33,{u"VALUE",1}}, {34,{u"TRUE",0}}, {35,{u"FALSE",0}},
    {36,{u"AND"}}, {37,{u"OR"}}, {38,{u"NOT",1}}, {39,{u"MOD",2}},
    {46,{u"VAR"}}, {48,{u"TEXT",2}}, {56,{u"PV"}}, {57,{u"FV"}}, {59,{u"PMT"}},
    {62,{u"IRR"}}, {63,{u"RAND",0}}, {64,{u"MATCH"}}, {65,{u"DATE",3}},
    {66,{u"TIME",3}}, {67,{u"DAY",1}}, {68,{u"MONTH",1}}, {69,{u"YEAR",1}},
    {71,{u"HOUR",1}}, {72,{u"MINUTE",1}}, {73,{u"SECOND",1}}, {74,{u"NOW",0}},
    {82,{u"SEARCH"}}, {97,{u"ATAN2",2}}, {98,{u"ASIN",1}}, {99,{u"ACOS",1}},
    {100,{u"CHOOSE"}}, {101,{u"HLOOKUP"}}, {102,{u"VLOOKUP"}}, {109,{u"LOG"}}, {111,{u"CHAR",1}},
    {112,{u"LOWER",1}}, {113,{u"UPPER",1}}, {115,{u"LEFT"}}, {116,{u"RIGHT"}},
    {117,{u"EXACT",2}}, {118,{u"TRIM",1}}, {119,{u"REPLACE",4}}, {120,{u"SUBSTITUTE"}},
    {121,{u"CODE",1}}, {124,{u"FIND"}}, {127,{u"ISTEXT",1}}, {128,{u"ISNUMBER",1}},
    {129,{u"ISBLANK",1}}, {140,{u"DATEVALUE",1}}, {141,{u"TIMEVALUE",1}},
    {167,{u"IPMT"}}, {168,{u"PPMT"}}, {169,{u"COUNTA"}}, {183,{u"PRODUCT"}},
    {184,{u"FACT",1}}, {193,{u"STDEVP"}}, {194,{u"VARP"}}, {212,{u"ROUNDUP",2}},
    {213,{u"ROUNDDOWN",2}}, {216,{u"RANK"}}, {221,{u"TODAY",0}}, {227,{u"MEDIAN"}},
    {228,{u"SUMPRODUCT"}}, {325,{u"LARGE",2}}, {326,{u"SMALL",2}}, {336,{u"CONCATENATE"}},
    {337,{u"POWER",2}}, {345,{u"SUMIF"}}, {346,{u"COUNTIF"}}, {347,{u"COUNTBLANK",1}},
};

QString cellReference(int row, quint16 encodedColumn, Address from, bool offsets)
{
    const bool relativeColumn = encodedColumn & 0x4000;
    const bool relativeRow = encodedColumn & 0x8000;
    int column = encodedColumn & 0xff;
    if (offsets && relativeColumn)
        column = (column + from.column) & 0xff;
    if (offsets && relativeRow)
        row = (row + from.row) & 0xffff;
    return (relativeColumn ? QString{} : u"$"_s) + columnName(column)
        + (relativeRow ? QString{} : u"$"_s) + QString::number(row + 1);
}

}

QString decodeFormula(QByteArrayView bytes, Address address, const QStringList &referenceSheets)
{
    const BinaryView binary(bytes);
    QStringList stack;
    qsizetype pos = 0;
    const auto byte = [&] { return binary.byte(pos++); };
    const auto word = [&] {
        const auto value = binary.word(pos);
        pos += 2;
        return value;
    };
    const auto pop = [&] {
        if (stack.isEmpty())
            throw InvalidRecord{};
        return stack.takeLast();
    };
    const auto field = [&](bool relative, bool range) {
        const auto firstRow = word();
        const auto lastRow = range ? word() : firstRow;
        const auto firstCol = word();
        auto result = cellReference(firstRow, firstCol, address, relative);
        if (range)
            result += u':' + cellReference(lastRow, word(), address, relative);
        return result;
    };
    const auto call = [&](int id, int count) {
        const auto fn = Functions.constFind(id);
        if (fn == Functions.cend())
            return false;
        const auto args = count < 0 ? fn->arguments : count;
        if (args < 0 || args > stack.size())
            return false;
        QStringList parameters;
        while (parameters.size() < args)
            parameters.prepend(pop());
        stack.append(fn->name.toString() + u'(' + parameters.join(u',') + u')');
        return true;
    };

    constexpr std::array<QStringView, 12> operators{u"+",u"-",u"*",u"/",u"^",u"&",u"<",u"<=",u"=",u">=",u">",u"<>"};
    try {
        while (pos < bytes.size()) {
            const auto raw = byte();
            if (raw >= 0x80 || stack.size() > 256)
                return {};
            const int token = raw >= 0x20 ? (raw & 0x1f) | 0x20 : raw;
            if (token >= 3 && token <= 14) {
                const auto right = pop();
                const auto left = pop();
                stack.append(u'(' + left + operators[size_t(token - 3)] + right + u')');
            } else {
                switch (token) {
                case 0x12: stack.append(u"(+"_s + pop() + u')'); break;
                case 0x13: stack.append(u"(-"_s + pop() + u')'); break;
                case 0x14: stack.append(u'(' + pop() + u"%)"); break;
                case 0x15: if (stack.isEmpty()) return {}; break;
                case 0x16: stack.append(QString{}); break;
                case 0x17: {
                    const auto length = byte();
                    auto text = binary.string(pos, length);
                    stack.append(u'"' + text.replace(u"\""_s, u"\"\""_s) + u'"');
                    break;
                }
                case 0x19: {
                    const auto kind = byte();
                    const auto value = word();
                    switch (kind) {
                    case 0x04: pos += (value + 1) * 2; break;
                    case 0x10: stack.append(u"SUM("_s + pop() + u')'); break;
                    case 0x01: case 0x02: case 0x08: case 0x40: case 0x41: break;
                    default: return {};
                    }
                    break;
                }
                case 0x1c: stack.append(biffError(byte())); break;
                case 0x1d: stack.append(byte() ? u"TRUE"_s : u"FALSE"_s); break;
                case 0x1e: stack.append(QString::number(word())); break;
                case 0x1f: {
                    const auto number = binary.number(pos);
                    pos += 8;
                    if (!std::isfinite(number))
                        return {};
                    stack.append(QString::number(number, 'g', 17));
                    break;
                }
                case 0x21: if (!call(word(), -1)) return {}; break;
                case 0x22: {
                    const auto count = byte();
                    if (count & 0x80 || !call(word(), count))
                        return {};
                    break;
                }
                case 0x24: case 0x25: stack.append(field(false, token == 0x25)); break;
                case 0x26: case 0x27: case 0x28: pos += 6; break;
                case 0x29: pos += 2; break;
                case 0x2a: case 0x2b: pos += token == 0x2a ? 4 : 8; stack.append(u"#REF!"_s); break;
                case 0x2c: case 0x2d: stack.append(field(true, token == 0x2d)); break;
                case 0x3a: case 0x3b: {
                    auto name = referenceSheets.value(word());
                    if (name.isEmpty())
                        return {};
                    name.replace(u"'"_s, u"''"_s);
                    stack.append(u'\'' + name + u"'!" + field(false, token == 0x3b));
                    break;
                }
                case 0x3c: case 0x3d: pos += token == 0x3c ? 6 : 10; stack.append(u"#REF!"_s); break;
                default: return {};
                }
            }
            if (!stack.isEmpty() && stack.last().size() > MaxCellText)
                return {};
        }
    } catch (const InvalidRecord &) {
        return {};
    }
    return pos == bytes.size() && stack.size() == 1 ? stack.first() : QString{};
}

}
