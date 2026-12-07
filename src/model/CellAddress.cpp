#include "model/CellAddress.h"

#include <QRegularExpression>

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
    static const QRegularExpression pattern(u"^\\$?([A-Za-z]{1,3})\\$?([1-9][0-9]{0,6})$"_s);
    const auto match = pattern.matchView(text);
    if (!match.hasMatch())
        return {};
    int column = 0;
    for (const auto letter : match.capturedView(1))
        column = column * 26 + letter.toUpper().unicode() - u'A' + 1;
    const Address result{match.capturedView(2).toInt() - 1, column - 1};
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
