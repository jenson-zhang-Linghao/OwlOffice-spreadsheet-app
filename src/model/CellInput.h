#pragma once

#include "model/Workbook.h"

namespace hump {

enum class CellInputSource { Editor, Csv };

Cell inputCell(Workbook &book, const Cell &previous, const QString &input,
               CellInputSource source = CellInputSource::Editor);
QString cellInputText(const Workbook &book, const Cell &cell);

}
