#pragma once

#include <QString>

namespace hump {

inline constexpr int MaxRows = 1'048'576;
inline constexpr int MaxColumns = 16'384;

using CellKey = quint64;

struct Address
{
    int row = -1;
    int column = -1;
    bool isValid() const;
    CellKey key() const;
    QString name() const;
    static Address fromKey(CellKey key);
    static Address parse(QStringView text);
    bool operator==(const Address &) const = default;
};

struct Range
{
    Address first;
    Address last;
    bool isValid() const;
    bool contains(Address cell) const;
    bool intersects(Range other) const;
    qint64 size() const;
    QString name() const;
    static Range parse(QStringView text);
    bool operator==(const Range &) const = default;
};

QString columnName(int column);

}
