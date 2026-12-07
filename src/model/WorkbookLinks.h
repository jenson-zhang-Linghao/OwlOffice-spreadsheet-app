#pragma once

#include "model/Cell.h"
#include "model/CellAddress.h"

#include <QMap>

namespace hump {

struct LinkedSheet
{
    QString name;
    QMap<CellKey, Value> cells;
    bool complete = false;
    bool operator==(const LinkedSheet &) const = default;
};

struct WorkbookLink
{
    QString target;
    QList<LinkedSheet> sheets;
    // Keep an unfamiliar link part in its original position in the workbook's link table.
    QByteArray originalPart;
    QByteArray originalRelationships;
    const LinkedSheet *sheet(QStringView name) const;
    bool operator==(const WorkbookLink &) const = default;
};

QString workbookLinkTarget(QString path, const QString &destination = {});
QString loadWorkbookLinkTarget(QString target, const QString &destination);
QString saveWorkbookLinkTarget(const QString &target, const QString &destination);
QString localWorkbookLinkPath(const QString &target);
QString workbookLinkDisplayPath(const QString &target);

}
