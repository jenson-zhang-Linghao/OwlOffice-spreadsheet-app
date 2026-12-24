#pragma once

#include <QByteArrayView>
#include <QString>
#include <QtEndian>
#include <bit>
#include <stdexcept>

namespace hump::xls {

struct InvalidRecord final : std::runtime_error
{
    InvalidRecord() : std::runtime_error("Invalid XLS record") {}
};

class BinaryView
{
public:
    BinaryView(QByteArrayView bytes) : m_bytes(bytes) {}

    qsizetype size() const { return m_bytes.size(); }

    QByteArrayView slice(qsizetype offset, qsizetype length) const
    {
        if (offset < 0 || length < 0 || offset > size() || length > size() - offset)
            throw InvalidRecord{};
        return m_bytes.sliced(offset, length);
    }

    quint8 byte(qsizetype offset) const { return quint8(slice(offset, 1).at(0)); }
    quint16 word(qsizetype offset) const { return qFromLittleEndian<quint16>(slice(offset, 2).data()); }
    quint32 dword(qsizetype offset) const { return qFromLittleEndian<quint32>(slice(offset, 4).data()); }
    quint64 qword(qsizetype offset) const { return qFromLittleEndian<quint64>(slice(offset, 8).data()); }
    double number(qsizetype offset) const { return std::bit_cast<double>(qword(offset)); }

    QString characters(qsizetype offset, qsizetype count, bool wide) const
    {
        const auto bytes = slice(offset, count * (wide ? 2 : 1));
        if (!wide)
            return QString::fromLatin1(bytes);
        QString text(count, Qt::Uninitialized);
        for (qsizetype i = 0; i < count; ++i)
            text[i] = QChar(qFromLittleEndian<quint16>(bytes.data() + i * 2));
        return text;
    }

    QString string(qsizetype &position, qsizetype count) const
    {
        const bool wide = byte(position++) & 1;
        auto text = characters(position, count, wide);
        position += count * (wide ? 2 : 1);
        return text;
    }

private:
    QByteArrayView m_bytes;
};

}
