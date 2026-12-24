#pragma once

#include "io/xls/XlsBinary.h"
#include "model/Cell.h"

#include <QList>
#include <stop_token>

namespace hump::xls {

inline constexpr quint16 Bof = 0x0809;
inline constexpr quint16 Eof = 0x000a;
inline constexpr quint16 ContinueRecord = 0x003c;
inline constexpr int BiffRows = 65'536;
inline constexpr int BiffColumns = 256;

struct Record
{
    quint16 id;
    BinaryView data;
    qsizetype end;
};

class Records
{
public:
    Records(QByteArrayView bytes, std::stop_token stop) : m_bytes(bytes), m_stop(stop) {}
    qsizetype size() const { return m_bytes.size(); }
    Record at(qsizetype offset) const;
    QList<Record> continued(Record first, qsizetype limit) const;
    void checkpoint() const;

private:
    BinaryView m_bytes;
    std::stop_token m_stop;
};

QStringList sharedStrings(const QList<Record> &blocks, const Records &records, bool &rich);
QString continuedString(const QList<Record> &blocks, qsizetype offset = 0);
QString biffError(quint8 code);

}
