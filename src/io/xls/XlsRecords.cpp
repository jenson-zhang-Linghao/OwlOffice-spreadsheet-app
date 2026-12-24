#include "io/xls/XlsRecords.h"

using namespace Qt::StringLiterals;

namespace hump::xls {
namespace {

class StringBlocks
{
public:
    StringBlocks(const QList<Record> &blocks, qsizetype offset) : m_blocks(blocks), m_offset(offset) {}

    quint32 read(int length)
    {
        quint32 value = 0;
        for (int i = 0; i < length; ++i) {
            if (m_offset == current().size())
                next();
            value |= quint32(current().byte(m_offset++)) << (8 * i);
        }
        return value;
    }

    QString characters(qsizetype count, bool wide)
    {
        if (count > MaxCellText)
            throw InvalidRecord{};
        QString result;
        result.reserve(count);
        while (count > 0) {
            if (m_offset == current().size()) {
                next();
                wide = current().byte(m_offset++) & 1;
            }
            const auto width = wide ? 2 : 1;
            const auto take = qMin(count, (current().size() - m_offset) / width);
            if (take <= 0)
                throw InvalidRecord{};
            result += current().characters(m_offset, take, wide);
            m_offset += take * width;
            count -= take;
        }
        return result;
    }

    void skip(quint64 length)
    {
        while (length) {
            if (m_offset == current().size())
                next();
            const auto take = qMin(length, quint64(current().size() - m_offset));
            m_offset += qsizetype(take);
            length -= take;
        }
    }

private:
    const BinaryView &current() const { return m_blocks.at(m_index).data; }

    void next()
    {
        if (++m_index >= m_blocks.size() || current().size() == 0)
            throw InvalidRecord{};
        m_offset = 0;
    }

    const QList<Record> &m_blocks;
    qsizetype m_offset;
    qsizetype m_index = 0;
};

}

void Records::checkpoint() const
{
    if (m_stop.stop_requested())
        throw InvalidRecord{};
}

Record Records::at(qsizetype offset) const
{
    checkpoint();
    const auto length = m_bytes.word(offset + 2);
    return {m_bytes.word(offset), m_bytes.slice(offset + 4, length), offset + 4 + length};
}

QList<Record> Records::continued(Record first, qsizetype limit) const
{
    QList<Record> blocks{first};
    for (auto offset = first.end; offset + 4 <= limit && m_bytes.word(offset) == ContinueRecord;) {
        const auto block = at(offset);
        if (block.end > limit)
            throw InvalidRecord{};
        blocks.append(block);
        offset = block.end;
    }
    return blocks;
}

QStringList sharedStrings(const QList<Record> &blocks, const Records &records, bool &rich)
{
    const auto count = blocks.first().data.dword(4);
    qsizetype size = 0;
    for (const auto &record : blocks)
        size += record.data.size();
    if (count > 2'000'000 || count > (size - 8) / 3)
        throw InvalidRecord{};
    StringBlocks source(blocks, 8);
    QStringList strings;
    strings.reserve(count);
    for (quint32 i = 0; i < count; ++i) {
        records.checkpoint();
        const auto length = source.read(2);
        const auto flags = source.read(1);
        const auto runs = (flags & 8) ? source.read(2) : 0;
        const auto extension = (flags & 4) ? source.read(4) : 0;
        strings.append(source.characters(length, flags & 1));
        source.skip(quint64(runs) * 4 + extension);
        rich |= runs || extension;
    }
    return strings;
}

QString continuedString(const QList<Record> &blocks, qsizetype offset)
{
    StringBlocks source(blocks, offset);
    const auto length = source.read(2);
    const auto flags = source.read(1);
    const auto runs = (flags & 8) ? source.read(2) : 0;
    const auto extension = (flags & 4) ? source.read(4) : 0;
    auto text = source.characters(length, flags & 1);
    source.skip(quint64(runs) * 4 + extension);
    return text;
}

QString biffError(quint8 code)
{
    switch (code) {
    case 0x00: return u"#NULL!"_s;
    case 0x07: return u"#DIV/0!"_s;
    case 0x17: return u"#REF!"_s;
    case 0x1d: return u"#NAME?"_s;
    case 0x24: return u"#NUM!"_s;
    case 0x2a: return u"#N/A"_s;
    default: return u"#VALUE!"_s;
    }
}

}
