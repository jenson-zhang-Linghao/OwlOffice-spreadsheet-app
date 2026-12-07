#pragma once

#include "io/zip/ZipPackage.h"
#include "model/Workbook.h"

namespace hump::xlsx {

QString workbookLinkPart(int index);
bool readWorkbookLink(const QByteArray &part, const QByteArray &relationships, const QString &path, WorkbookLink &link);
void writeWorkbookLinks(ZipPackage &parts, const Workbook &book, const QString &path);

}
