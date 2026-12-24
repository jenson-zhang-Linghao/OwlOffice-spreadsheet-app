#pragma once

#include "formula/FormulaEngine.h"
#include "model/CellInput.h"

#include <QDateTime>
#include <QLockFile>
#include <memory>
#include <mutex>

namespace hump {

struct WorkbookDraft
{
    Workbook book;
    FormulaResults results;
    QString originalPath;
    Address selection;
    std::optional<PendingCellInput> input;
};

struct DraftEntry
{
    QString id;
    QString originalPath;
    QDateTime updated;
    bool readable = false;
};

class DraftStore;

class DraftSlot final
{
public:
    bool save(const WorkbookDraft &draft, QString &error);
    bool load(WorkbookDraft &draft, QString &error) const;
    bool discard(QString &error);

private:
    friend class DraftStore;
    explicit DraftSlot(QString file);

    const QString m_file;
    QLockFile m_lock;
    std::mutex m_commit;
    bool m_retired = false;
};

class DraftStore
{
public:
    explicit DraftStore(QString directory = {});
    QList<DraftEntry> entries(QStringView originalPath = {}) const;
    std::shared_ptr<DraftSlot> create(QString &error) const;
    std::shared_ptr<DraftSlot> claim(const QString &id) const;

private:
    const QString m_directory;
};

}
