#pragma once

#include "model/Workbook.h"

namespace hump {

struct PendingCellInput
{
    Address address;
    QString text;
    int cursor = 0;
    bool inlineEditor = false;
    bool operator==(const PendingCellInput &) const = default;
};

enum class CellInputSource { Editor, Csv };

Cell inputCell(Workbook &book, const Cell &previous, const QString &input,
               CellInputSource source = CellInputSource::Editor);
QString cellInputText(const Workbook &book, const Cell &cell);

}
