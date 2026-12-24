#pragma once

#include "io/xls/XlsRecords.h"
#include "model/Workbook.h"

namespace hump::xls {

class Styles
{
public:
    void read(const Record &record);
    int cell(int index, Workbook &book);

private:
    QColor color(int index) const;
    CellStyle convert(const BinaryView &frame) const;

    QList<BinaryView> m_frames;
    QList<BinaryView> m_fonts;
    QList<QColor> m_palette;
    QHash<int, QString> m_formats;
    QHash<int, int> m_indices;
};

}
