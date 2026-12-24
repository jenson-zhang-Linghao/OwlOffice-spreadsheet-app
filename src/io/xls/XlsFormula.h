#pragma once

#include "model/CellAddress.h"

#include <QByteArrayView>
#include <QStringList>

namespace hump::xls {

QString decodeFormula(QByteArrayView bytes, Address address, const QStringList &referenceSheets);

}
