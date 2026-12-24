#pragma once

#include <atomic>
#include <cstdint>
#include <stop_token>

class QByteArray;
class QString;
class QStringView;

namespace hump {

enum class WorkbookReadStage { ReadFile, ExtractPackage, ParseWorkbook, BuildSheet, CalculateFormulas, PrepareView };

struct WorkbookReadProgress
{
    struct Snapshot
    {
        WorkbookReadStage stage;
        int percent;
    };

    std::stop_source stop;

    void begin(WorkbookReadStage stage)
    {
        m_state.store(std::uint32_t(stage) << 8, std::memory_order_relaxed);
    }

    void report(std::int64_t completed, std::int64_t total)
    {
        if (total > 0) {
            const auto progress = completed >= total ? 100 : completed * 100 / total;
            const auto state = m_state.load(std::memory_order_relaxed);
            m_state.store((state & ~0xffu) | std::uint32_t(progress + 1), std::memory_order_relaxed);
        }
    }

    Snapshot snapshot() const
    {
        const auto state = m_state.load(std::memory_order_relaxed);
        return {WorkbookReadStage(state >> 8), int(state & 0xff) - 1};
    }

private:
    std::atomic<std::uint32_t> m_state{0};
};

bool readWorkbookBytes(const QString &path, QByteArray &bytes, std::int64_t limit,
                       QString &error, QStringView limitMessage, WorkbookReadProgress *progress = nullptr);

}
