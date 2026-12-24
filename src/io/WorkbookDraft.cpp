#include "io/WorkbookDraft.h"
#include "io/xlsx/XlsxFile.h"
#include "ui/UiLanguage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <numeric>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

// Listing drafts opens only the first ZIP member. Keep metadata before the XLSX entries.
const auto MetadataPart = u"0-recovery.json"_s;
const auto DraftSuffix = u".draft"_s;
constexpr int MetadataLimit = 1024 * 1024;
constexpr qint64 PackageLimit = 256 * 1024 * 1024;
constexpr int EntryLimit = 10'000;
constexpr int Version = 1;

QString draftDirectory(QString directory)
{
    if (!directory.isEmpty())
        return QDir::cleanPath(directory);
    const auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return data.isEmpty() ? QString{} : QDir(data).filePath(u"Recovery"_s);
}

QString fileName(const QString &id)
{
    return id + DraftSuffix;
}

QJsonObject metadata(const QByteArray &bytes)
{
    const auto data = QJsonDocument::fromJson(bytes).object();
    if (data.value(u"version"_s).toInt() != Version || !data.value(u"originalPath"_s).isString()
        || !QDateTime::fromString(data.value(u"updated"_s).toString(), Qt::ISODateWithMs).isValid())
        return {};
    const auto origin = data.value(u"originalPath"_s).toString();
    if (!origin.isEmpty() && !QDir::isAbsolutePath(origin))
        return {};
    return data;
}

QByteArray snapshotMetadata(const WorkbookDraft &draft)
{
    QJsonObject data{
        {u"version"_s, Version},
        {u"originalPath"_s, draft.originalPath},
        {u"updated"_s, QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {u"selection"_s, draft.selection.name()},
        {u"compatibility"_s, QJsonArray::fromStringList(draft.book.compatibility.values())}
    };
    if (draft.input) {
        const auto &input = *draft.input;
        data.insert(u"input"_s, QJsonObject{
            {u"cell"_s, input.address.name()}, {u"text"_s, input.text}, {u"cursor"_s, input.cursor},
            {u"inline"_s, input.inlineEditor}
        });
    }
    return QJsonDocument(data).toJson(QJsonDocument::Compact);
}

}

DraftSlot::DraftSlot(QString file)
    : m_file(std::move(file)), m_lock(m_file + u".lock")
{
    // A live session keeps its lock even if its most recent edit was days ago.
    m_lock.setStaleLockTime(0);
}

bool DraftSlot::save(const WorkbookDraft &draft, QString &error)
{
    ZipPackage parts;
    if (!xlsx::encodePackage(m_file, draft.book, draft.results, parts, error))
        return false;
    const auto description = snapshotMetadata(draft);
    parts.insert(MetadataPart, description);
    const auto bytes = std::accumulate(parts.cbegin(), parts.cend(), qint64{}, [](qint64 size, const QByteArray &part) {
        return size + part.size();
    });
    if (description.size() > MetadataLimit || bytes > PackageLimit || parts.size() > EntryLimit) {
        error = uiText(u"工作簿超过草稿容量上限。");
        return false;
    }
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
#ifdef Q_OS_UNIX
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        error = file.errorString();
        return false;
    }
#endif
    if (!writeZipContents(file, parts, error))
        return false;
    if (file.pos() > PackageLimit) {
        error = uiText(u"工作簿超过草稿容量上限。");
        return false;
    }
    const std::lock_guard hold(m_commit);
    if (m_retired)
        return true;
    if (!file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

bool DraftSlot::load(WorkbookDraft &draft, QString &error) const
{
    ZipPackage parts;
    if (!readZip(m_file, parts, error))
        return false;
    const auto description = parts.take(MetadataPart);
    const auto data = description.size() <= MetadataLimit ? metadata(description) : QJsonObject{};
    if (data.isEmpty()) {
        error = uiText(u"草稿信息损坏或版本不受支持。");
        return false;
    }
    WorkbookDraft snapshot;
    if (!xlsx::decodePackage(std::move(parts), m_file, snapshot.book, error, nullptr, nullptr, &snapshot.results))
        return false;
    if (snapshot.book.protectedDocument) {
        error = uiText(u"不能恢复受保护工作簿的草稿。");
        return false;
    }
    snapshot.originalPath = data.value(u"originalPath"_s).toString();
    snapshot.book.filePath = snapshot.originalPath;
    for (const auto &feature : data.value(u"compatibility"_s).toArray()) {
        if (feature.isString())
            snapshot.book.compatibility.insert(feature.toString());
    }
    snapshot.selection = Address::parse(data.value(u"selection"_s).toString());
    const auto input = data.value(u"input"_s).toObject();
    if (!input.isEmpty()) {
        const auto address = Address::parse(input.value(u"cell"_s).toString());
        const auto value = input.value(u"text"_s);
        const auto text = value.toString();
        if (!address.isValid() || !value.isString() || text.size() > MaxCellText) {
            error = uiText(u"草稿中的单元格输入无效。");
            return false;
        }
        snapshot.input = PendingCellInput{address, text, qBound(0, input.value(u"cursor"_s).toInt(), int(text.size())),
                                          input.value(u"inline"_s).toBool()};
    }
    draft = std::move(snapshot);
    return true;
}

bool DraftSlot::discard(QString &error)
{
    const std::lock_guard hold(m_commit);
    m_retired = true;
    QFile file(m_file);
    if (file.exists() && !file.remove()) {
        error = file.errorString();
        return false;
    }
    return true;
}

DraftStore::DraftStore(QString directory) : m_directory(draftDirectory(std::move(directory)))
{
}

std::shared_ptr<DraftSlot> DraftStore::create(QString &error) const
{
    if (m_directory.isEmpty() || !QDir().mkpath(m_directory)) {
        error = uiText(u"无法创建本地草稿目录。");
        return {};
    }
#ifdef Q_OS_UNIX
    if (!QFile::setPermissions(m_directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
        error = uiText(u"无法保护本地草稿目录。");
        return {};
    }
#endif
    auto slot = claim(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!slot)
        error = uiText(u"无法锁定本地草稿。");
    return slot;
}

std::shared_ptr<DraftSlot> DraftStore::claim(const QString &id) const
{
    if (m_directory.isEmpty() || id.size() != 36 || QUuid::fromString(id).isNull()
        || QUuid::fromString(id).toString(QUuid::WithoutBraces) != id)
        return {};
    const auto path = QDir(m_directory).filePath(fileName(id));
    auto slot = std::shared_ptr<DraftSlot>(new DraftSlot(path));
    return slot->m_lock.tryLock() ? slot : nullptr;
}

QList<DraftEntry> DraftStore::entries(QStringView originalPath) const
{
    QList<DraftEntry> list;
    if (m_directory.isEmpty())
        return list;
    const QDir directory(m_directory);
    for (const auto &file : directory.entryInfoList({u"*.draft"_s}, QDir::Files | QDir::NoSymLinks)) {
        const auto id = file.completeBaseName();
        const auto slot = claim(id);
        if (!slot)
            continue;
        QByteArray bytes;
        const auto data = readFirstZipPart(file.filePath(), MetadataPart, bytes, MetadataLimit)
            ? metadata(bytes) : QJsonObject{};
        const auto origin = data.value(u"originalPath"_s).toString();
        if (!originalPath.isEmpty() && (data.isEmpty() || origin != originalPath))
            continue;
        const auto updated = data.isEmpty() ? file.lastModified() : QDateTime::fromString(data.value(u"updated"_s).toString(), Qt::ISODateWithMs);
        list.append({id, origin, updated, !data.isEmpty()});
    }
    std::sort(list.begin(), list.end(), [](const DraftEntry &a, const DraftEntry &b) {
        return a.updated == b.updated ? a.id < b.id : a.updated > b.updated;
    });
    return list;
}

}
