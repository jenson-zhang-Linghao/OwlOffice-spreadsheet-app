#include "io/xls/XlsCompoundFile.h"
#include "io/xls/XlsBinary.h"

#include <QHash>
#include <QSet>
#include <algorithm>
#include <optional>

using namespace Qt::StringLiterals;

namespace hump::xls {
namespace {

constexpr auto Signature = QByteArrayView("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8);
constexpr quint32 NoStream = 0xffffffffu;
constexpr quint32 End = 0xfffffffeu;
constexpr qsizetype MiniSectorSize = 64;

struct Entry
{
    QString name;
    quint8 type;
    quint32 left;
    quint32 right;
    quint32 child;
    quint32 start;
    quint64 size;
};

class CompoundFile
{
public:
    CompoundFile(QByteArrayView bytes, std::stop_token stop) : m_file(bytes), m_stop(stop)
    {
        const auto major = m_file.word(26);
        const auto sectorShift = m_file.word(30);
        if (!((major == 3 && sectorShift == 9) || (major == 4 && sectorShift == 12))
            || m_file.word(28) != 0xfffe || m_file.word(32) != 6 || m_file.dword(56) != 4096)
            throw InvalidRecord{};
        m_sectorSize = qsizetype(1) << sectorShift;
        if (bytes.size() < 3 * m_sectorSize || bytes.size() % m_sectorSize != 0)
            throw InvalidRecord{};
        m_sectorCount = bytes.size() / m_sectorSize - 1;
        const auto fatCount = m_file.dword(44);
        const auto difatCount = m_file.dword(72);
        if (!fatCount || fatCount > m_sectorCount || difatCount > m_sectorCount
            || quint64(fatCount) * m_sectorSize / 4 < quint64(m_sectorCount))
            throw InvalidRecord{};

        QList<quint32> fatSectors;
        QSet<quint32> seenFat;
        const auto addFat = [&](quint32 id) {
            if (id == NoStream)
                return;
            if (id >= m_sectorCount || seenFat.contains(id) || fatSectors.size() >= fatCount)
                throw InvalidRecord{};
            seenFat.insert(id);
            fatSectors.append(id);
        };
        for (qsizetype i = 76; i < 512; i += 4)
            addFat(m_file.dword(i));
        auto next = m_file.dword(68);
        QSet<quint32> seenDifat;
        for (quint32 i = 0; i < difatCount; ++i) {
            checkpoint();
            if (seenDifat.contains(next))
                throw InvalidRecord{};
            seenDifat.insert(next);
            const BinaryView block(sector(next));
            for (qsizetype at = 0; at < m_sectorSize - 4; at += 4)
                addFat(block.dword(at));
            next = block.dword(m_sectorSize - 4);
        }
        if (fatSectors.size() != fatCount || (difatCount && next != End))
            throw InvalidRecord{};
        m_fat.reserve(m_sectorCount);
        for (const auto id : fatSectors) {
            checkpoint();
            const BinaryView block(sector(id));
            for (qsizetype at = 0; at < m_sectorSize && m_fat.size() < m_sectorCount; at += 4)
                m_fat.append(block.dword(at));
        }
        const auto directory = regular(m_file.dword(48), major == 4
            ? std::optional(quint64(m_file.dword(40)) * m_sectorSize) : std::nullopt);
        const BinaryView entries(directory);
        const auto entryAt = [&](quint32 index) {
            if (index >= directory.size() / 128)
                throw InvalidRecord{};
            const BinaryView entry(entries.slice(qsizetype(index) * 128, 128));
            const auto nameLength = entry.word(64);
            if (nameLength < 2 || nameLength > 64 || nameLength % 2 || entry.word(nameLength - 2) != 0)
                throw InvalidRecord{};
            return Entry{entry.characters(0, nameLength / 2 - 1, true), entry.byte(66), entry.dword(68),
                         entry.dword(72), entry.dword(76), entry.dword(116),
                         major == 3 ? entry.dword(120) : entry.qword(120)};
        };
        m_root = entryAt(0);
        if (m_root.type != 5)
            throw InvalidRecord{};
        QList<quint32> pending{m_root.child};
        QSet<quint32> seen{0};
        while (!pending.isEmpty()) {
            checkpoint();
            const auto index = pending.takeLast();
            if (index == NoStream)
                continue;
            if (seen.contains(index))
                throw InvalidRecord{};
            seen.insert(index);
            const auto entry = entryAt(index);
            const auto name = entry.name.toCaseFolded();
            if ((entry.type != 1 && entry.type != 2) || m_entries.contains(name))
                throw InvalidRecord{};
            m_entries.insert(name, entry);
            pending.append(entry.left);
            pending.append(entry.right);
        }
    }

    WorkbookStream workbook() const
    {
        WorkbookStream result;
        if (m_entries.contains(u"encryptedpackage"_s)) {
            result.encrypted = true;
            return result;
        }

        auto found = m_entries.constFind(u"workbook"_s);
        if (found == m_entries.cend())
            found = m_entries.constFind(u"book"_s);
        if (found == m_entries.cend() || found->type != 2 || !found->size)
            return result;
        if (found->size >= 4096) {
            result.bytes = regular(found->start, found->size);
        } else {
            const auto miniTable = regular(m_file.dword(60), quint64(m_file.dword(64)) * m_sectorSize);
            const auto miniStream = regular(m_root.start, m_root.size);
            const BinaryView table(miniTable);
            QList<quint32> fat;
            const auto limit = qMin(miniTable.size() / 4, miniStream.size() / MiniSectorSize);
            fat.reserve(limit);
            for (qsizetype i = 0; i < limit; ++i)
                fat.append(table.dword(i * 4));
            const auto sectors = chain(found->start, fat, (found->size + MiniSectorSize - 1) / MiniSectorSize);
            const QByteArrayView storage(miniStream);
            for (const auto id : sectors)
                result.bytes.append(storage.sliced(qsizetype(id) * MiniSectorSize, MiniSectorSize));
            result.bytes.truncate(qsizetype(found->size));
        }

        static const QSet<QString> metadata{u"workbook"_s, u"book"_s, u'\x05' + u"summaryinformation"_s,
            u'\x05' + u"documentsummaryinformation"_s, u'\x01' + u"compobj"_s, u'\x01' + u"ole"_s};
        for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it)
            result.hasAttachments |= !metadata.contains(it.key());
        return result;
    }

private:
    void checkpoint() const
    {
        if (m_stop.stop_requested())
            throw InvalidRecord{};
    }

    QByteArrayView sector(quint32 id) const
    {
        if (id >= m_sectorCount)
            throw InvalidRecord{};
        return m_file.slice((qsizetype(id) + 1) * m_sectorSize, m_sectorSize);
    }

    QList<quint32> chain(quint32 start, const QList<quint32> &table, std::optional<quint64> count) const
    {
        if (count && *count > quint64(table.size()))
            throw InvalidRecord{};
        QList<quint32> sectors;
        QSet<quint32> seen;
        for (auto id = start; id != End; id = table.at(id)) {
            checkpoint();
            if (id >= table.size() || seen.contains(id) || (count && quint64(sectors.size()) >= *count))
                throw InvalidRecord{};
            seen.insert(id);
            sectors.append(id);
        }
        if (count && quint64(sectors.size()) != *count)
            throw InvalidRecord{};
        return sectors;
    }

    QByteArray regular(quint32 start, std::optional<quint64> size) const
    {
        if (size && !*size)
            return {};
        if (size && *size > quint64(m_file.size()))
            throw InvalidRecord{};
        const auto sectors = chain(start, m_fat, size ? std::optional((*size + m_sectorSize - 1) / m_sectorSize) : std::nullopt);
        QByteArray result;
        const auto length = size ? qsizetype(*size) : sectors.size() * m_sectorSize;
        result.reserve(length);
        for (const auto id : sectors)
            result.append(sector(id).first(qMin(m_sectorSize, length - result.size())));
        return result;
    }

    BinaryView m_file;
    std::stop_token m_stop;
    qsizetype m_sectorSize = 0;
    qsizetype m_sectorCount = 0;
    QList<quint32> m_fat;
    QHash<QString, Entry> m_entries;
    Entry m_root{};
};

}

bool isCompoundFile(QByteArrayView bytes)
{
    return bytes.startsWith(Signature);
}

WorkbookStream readWorkbookStream(QByteArrayView file, std::stop_token stop)
{
    return CompoundFile(file, stop).workbook();
}

}
