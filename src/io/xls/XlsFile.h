#pragma once

#include "io/WorkbookReadProgress.h"
#include "model/Workbook.h"

namespace hump {

bool readXls(const QString &path, Workbook &book, QString &error, WorkbookReadProgress *progress = nullptr);

}
