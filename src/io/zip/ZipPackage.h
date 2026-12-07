#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

namespace hump {

using ZipPackage = QMap<QString, QByteArray>;
bool readZip(const QString &path, ZipPackage &parts, QString &error);
bool writeZip(const QString &path, const ZipPackage &parts, QString &error);

}
