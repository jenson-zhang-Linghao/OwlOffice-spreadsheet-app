#pragma once

#include "model/Workbook.h"

namespace hump::xlsx {

inline constexpr auto SpreadsheetNs = u"http://schemas.openxmlformats.org/spreadsheetml/2006/main";
inline constexpr auto OfficeRelsNs = u"http://schemas.openxmlformats.org/officeDocument/2006/relationships";
inline constexpr auto PackageRelsNs = u"http://schemas.openxmlformats.org/package/2006/relationships";
inline constexpr auto ContentTypesNs = u"http://schemas.openxmlformats.org/package/2006/content-types";

bool readStyles(const QByteArray &xml, const QByteArray &theme, Workbook &book, QList<CellStyle> &differential, QString &error);
QByteArray writeStyles(const Workbook &book, int &originalDifferentialCount, QString &error);

}
