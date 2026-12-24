#include "io/WorkbookReadProgress.h"

#include <QFile>
#include <utility>

namespace hump {

bool readWorkbookBytes(const QString &path, QByteArray &bytes, std::int64_t limit,
                       QString &error, QStringView limitMessage, WorkbookReadProgress *progress)
{
    const auto stop = progress ? progress->stop.get_token() : std::stop_token{};
    if (stop.stop_requested())
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    const auto expected = file.size();
    if (expected > limit) {
        error = limitMessage.toString();
        return false;
    }
    if (!progress) {
        auto data = file.read(limit + 1);
        if (file.error() != QFileDevice::NoError || data.size() > limit) {
            error = limitMessage.toString();
            return false;
        }
        bytes = std::move(data);
        return true;
    }

    constexpr qint64 ChunkSize = 1024 * 1024;
    QByteArray data;
    data.reserve(expected);
    progress->begin(WorkbookReadStage::ReadFile);
    progress->report(0, expected);
    while (!file.atEnd()) {
        if (stop.stop_requested())
            return false;
        const auto oldSize = data.size();
        const auto remaining = expected > oldSize ? expected - oldSize : limit + 1 - oldSize;
        const auto wanted = qMin<qint64>(ChunkSize, remaining);
        data.resize(oldSize + wanted);
        const auto count = file.read(data.data() + oldSize, wanted);
        if (count < 0 || oldSize + count > limit) {
            error = limitMessage.toString();
            return false;
        }
        data.resize(oldSize + count);
        progress->report(data.size(), expected);
        if (count == 0)
            break;
    }
    if (stop.stop_requested())
        return false;
    bytes = std::move(data);
    return true;
}

}
