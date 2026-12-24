#include "io/zip/ZipPackage.h"
#include "ui/UiLanguage.h"
#include "io/zip/ArchiveApi.h"

#include <QFile>
#include <QSaveFile>
#include <memory>
#include <sys/stat.h>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr qint64 MaxPackageBytes = 256 * 1024 * 1024;

QString archiveError(archive *archive, const QString &message)
{
    const auto *details = archive_error_string(archive);
    return details ? message + u"（%1）"_s.arg(QString::fromUtf8(details)) : message;
}

auto writeToDevice(archive *, void *data, const void *bytes, size_t size)
    -> decltype(archive_write_data(nullptr, nullptr, 0))
{
    return static_cast<QIODevice *>(data)->write(static_cast<const char *>(bytes), qint64(size));
}

}

bool readZip(const QString &path, ZipPackage &parts, QString &error, WorkbookReadProgress *progress)
{
    const auto stop = progress ? progress->stop.get_token() : std::stop_token{};
    QByteArray bytes;
    if (!readWorkbookBytes(path, bytes, MaxPackageBytes, error, uiText(u"无法完整读取工作簿或文件超过 256 MB。"), progress))
        return false;
    if (progress)
        progress->begin(WorkbookReadStage::ExtractPackage);
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    if (!reader) {
        error = uiText(u"无法初始化 ZIP 读取器。");
        return false;
    }
    archive_read_support_format_zip(reader.get());
    if (archive_read_open_memory(reader.get(), bytes.constData(), bytes.size()) != ARCHIVE_OK) {
        error = archiveError(reader.get(), uiText(u"无法读取 XLSX 压缩包。"));
        return false;
    }

    ZipPackage result;
    qint64 extracted = 0;
    int entries = 0;
    archive_entry *entry = nullptr;
    int status = 0;
    while (!stop.stop_requested() && (status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK) {
        if (++entries > 10'000) {
            error = uiText(u"工作簿内的 ZIP 条目过多。");
            return false;
        }
        if (archive_entry_filetype(entry) == S_IFDIR)
            continue;
        const char *name = archive_entry_pathname_utf8(entry);
        if (!name)
            name = archive_entry_pathname(entry);
        const auto key = QString::fromUtf8(name);
        if (archive_entry_filetype(entry) != S_IFREG || key.isEmpty() || result.contains(key)) {
            error = uiText(u"工作簿压缩包包含无效或重复的文件条目。");
            return false;
        }

        QByteArray data;
        char buffer[32 * 1024];
        for (;;) {
            if (stop.stop_requested())
                return false;
            const auto count = archive_read_data(reader.get(), buffer, sizeof(buffer));
            if (count == 0)
                break;
            if (count < 0) {
                error = archiveError(reader.get(), uiText(u"工作簿条目解压失败。"));
                return false;
            }
            extracted += count;
            if (extracted > MaxPackageBytes) {
                error = uiText(u"工作簿解压后超过 256 MB。");
                return false;
            }
            data.append(buffer, count);
        }
        result.insert(key, std::move(data));
    }
    if (stop.stop_requested())
        return false;
    if (status != ARCHIVE_EOF) {
        error = archiveError(reader.get(), uiText(u"工作簿压缩包不完整。"));
        return false;
    }
    parts = std::move(result);
    return true;
}

bool readFirstZipPart(const QString &path, QStringView name, QByteArray &data, int limit)
{
    struct Input {
        QFile file;
        char buffer[16 * 1024];
    } input{QFile(path)};
    if (!input.file.open(QIODevice::ReadOnly))
        return false;
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    if (!reader || archive_read_support_format_zip_streamable(reader.get()) != ARCHIVE_OK)
        return false;
    const auto read = [](archive *, void *context, const void **bytes)
        -> decltype(archive_read_data(nullptr, nullptr, 0)) {
        auto &in = *static_cast<Input *>(context);
        *bytes = in.buffer;
        return in.file.read(in.buffer, sizeof(in.buffer));
    };
    if (archive_read_open(reader.get(), &input, nullptr, read, nullptr) != ARCHIVE_OK)
        return false;
    archive_entry *entry = nullptr;
    if (archive_read_next_header(reader.get(), &entry) != ARCHIVE_OK || archive_entry_filetype(entry) != S_IFREG
        || QString::fromUtf8(archive_entry_pathname(entry)) != name)
        return false;
    QByteArray buffer(limit + 1, Qt::Uninitialized);
    qsizetype size = 0;
    while (size <= limit) {
        const auto read = archive_read_data(reader.get(), buffer.data() + size, buffer.size() - size);
        if (read < 0)
            return false;
        if (read == 0) {
            buffer.truncate(size);
            data = std::move(buffer);
            return true;
        }
        size += read;
    }
    return false;
}

bool writeZipContents(QIODevice &file, const ZipPackage &parts, QString &error)
{
    std::unique_ptr<archive, decltype(&archive_write_free)> writer(archive_write_new(), archive_write_free);
    if (!writer) {
        error = uiText(u"无法初始化 ZIP 写入器。");
        return false;
    }
    if (archive_write_set_format_zip(writer.get()) != ARCHIVE_OK
        || archive_write_set_bytes_in_last_block(writer.get(), 1) != ARCHIVE_OK
        || archive_write_open(writer.get(), &file, nullptr, writeToDevice, nullptr) != ARCHIVE_OK) {
        error = archiveError(writer.get(), uiText(u"无法创建 XLSX 压缩包。"));
        return false;
    }
    for (auto it = parts.cbegin(); it != parts.cend(); ++it) {
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(archive_entry_new(), archive_entry_free);
        if (!entry) {
            error = uiText(u"无法创建 XLSX 压缩包条目。");
            return false;
        }
        archive_entry_set_pathname_utf8(entry.get(), it.key().toUtf8().constData());
        archive_entry_set_mode(entry.get(), S_IFREG | 0644);
        archive_entry_set_size(entry.get(), it.value().size());
        if (archive_write_header(writer.get(), entry.get()) != ARCHIVE_OK
            || archive_write_data(writer.get(), it.value().constData(), it.value().size()) != it.value().size()) {
            error = archiveError(writer.get(), uiText(u"写入 XLSX 条目失败。"));
            return false;
        }
    }
    if (archive_write_close(writer.get()) != ARCHIVE_OK) {
        error = archiveError(writer.get(), uiText(u"无法完成 XLSX 压缩包。"));
        return false;
    }
    return true;
}

bool writeZip(const QString &path, const ZipPackage &parts, QString &error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (!writeZipContents(file, parts, error))
        return false;
    if (!file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

}
