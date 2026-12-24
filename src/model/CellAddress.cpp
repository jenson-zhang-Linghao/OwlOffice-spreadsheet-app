#include "model/CellAddress.h"

using namespace Qt::StringLiterals;

namespace hump {

bool Address::isValid() const
{
    return row >= 0 && row < MaxRows && column >= 0 && column < MaxColumns;
}

CellKey Address::key() const
{
    return CellKey(row) * MaxColumns + column;
}

Address Address::fromKey(CellKey key)
{
    return {int(key / MaxColumns), int(key % MaxColumns)};
}

QString columnName(int column)
{
    QString name;
    while (column >= 0) {
        name.prepend(QChar(u'A' + column % 26));
        column = column / 26 - 1;
    }
    return name;
}

QString Address::name() const
{
    return isValid() ? columnName(column) + QString::number(row + 1) : u"#REF!"_s;
}

Address Address::parse(QStringView text)
{
    // The stored cell reference is ASCII even when the sheet name is Unicode.
    if (text.endsWith(u'\n'))
        text.chop(1);
    if (text.startsWith(u'$'))
        text = text.sliced(1);
    int column = 0;
    qsizetype count = 0;
    while (count < text.size() && count < 3) {
        const auto letter = text.at(count).unicode() | 0x20;
        if (letter < u'a' || letter > u'z')
            break;
        column = column * 26 + int(letter - u'a' + 1);
        ++count;
    }
    if (count == 0)
        return {};
    auto digits = text.sliced(count);
    if (digits.startsWith(u'$'))
        digits = digits.sliced(1);
    if (digits.isEmpty() || digits.size() > 7 || digits.startsWith(u'0'))
        return {};

    int row = 0;
    for (const auto digit : digits) {
        if (digit < u'0' || digit > u'9')
            return {};
        row = row * 10 + int(digit.unicode() - u'0');
    }
    const Address result{row - 1, column - 1};
    return result.isValid() ? result : Address{};
}

bool Range::isValid() const
{
    return first.isValid() && last.isValid()
        && first.row <= last.row && first.column <= last.column;
}

bool Range::contains(Address cell) const
{
    return cell.row >= first.row && cell.row <= last.row
        && cell.column >= first.column && cell.column <= last.column;
}

bool Range::intersects(Range other) const
{
    return first.row <= other.last.row && last.row >= other.first.row
        && first.column <= other.last.column && last.column >= other.first.column;
}

qint64 Range::size() const
{
    return isValid() ? qint64(last.row - first.row + 1) * (last.column - first.column + 1) : 0;
}

QString Range::name() const
{
    return first == last ? first.name() : first.name() + u':' + last.name();
}

Range Range::parse(QStringView text)
{
    const auto colon = text.indexOf(u':');
    const auto first = Address::parse(text.left(colon < 0 ? text.size() : colon));
    const auto last = colon < 0 ? first : Address::parse(text.sliced(colon + 1));
    if (!first.isValid() || !last.isValid())
        return {};
    return {{qMin(first.row, last.row), qMin(first.column, last.column)},
            {qMax(first.row, last.row), qMax(first.column, last.column)}};
}

}
