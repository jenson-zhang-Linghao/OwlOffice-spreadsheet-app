#pragma once

#include <QByteArrayView>
#include <QString>

namespace FontFamilyNames {

bool containsHan(QStringView name);
QString chineseName(QByteArrayView nameTable);
QString displayName(const QString &family);

}
