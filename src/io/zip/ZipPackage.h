#pragma once

#include "io/WorkbookReadProgress.h"

#include <QByteArray>
#include <QMap>
#include <QString>

class QIODevice;

namespace hump {

using ZipPackage = QMap<QString, QByteArray>;
bool readZip(const QString &path, ZipPackage &parts, QString &error, WorkbookReadProgress *progress = nullptr);
bool readFirstZipPart(const QString &path, QStringView name, QByteArray &data, int limit);
bool writeZipContents(QIODevice &file, const ZipPackage &parts, QString &error);
bool writeZip(const QString &path, const ZipPackage &parts, QString &error);

}
