#pragma once

#include "formula/FunctionCatalog.h"

#include <optional>

namespace hump {

struct FormulaToken
{
    qsizetype start;
    qsizetype end;
};

struct FormulaCaret
{
    const FunctionInfo *function = nullptr;
    int argument = 0;
    std::optional<FormulaToken> completion;
};

FormulaCaret formulaCaret(QStringView text, qsizetype position);
bool canPointAtFormulaOperand(QStringView text, qsizetype start, qsizetype end);

}
