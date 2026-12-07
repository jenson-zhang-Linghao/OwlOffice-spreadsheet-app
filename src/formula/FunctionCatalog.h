#pragma once

#include <QStringView>
#include <span>

namespace hump {

enum class FunctionCategory { Finance, Logic, Text, Date, Lookup, Math, Statistics };

struct FunctionInfo
{
    FunctionCategory category;
    QStringView name;
    QStringView description;
    QStringView parameters;
    int required;
    bool usesSelection = false;
};

std::span<const FunctionInfo> functionCatalog();
const FunctionInfo *functionInfo(QStringView name);
QStringView functionCategoryName(FunctionCategory category);

}
