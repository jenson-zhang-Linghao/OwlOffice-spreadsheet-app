#pragma once

#include "model/Sheet.h"
#include "model/WorkbookLinks.h"

#include <optional>

namespace hump {

struct DefinedName
{
    QString name;
    QString formula;
    QString scope; // Empty for workbook scope.
    QString comment;
    bool hidden = false;
    bool operator==(const DefinedName &) const = default;
};

struct Workbook
{
    QList<Sheet> sheets;
    QList<CellStyle> styles{CellStyle{}};
    QByteArray originalStyleSheet;
    QByteArray originalTheme;
    int active = 0;
    bool date1904 = false;
    bool protectedDocument = false;
    std::optional<bool> chartTrackingRefBase;
    QSet<QString> compatibility;
    QByteArray commentPeople;
    QString filePath;
    QList<WorkbookLink> links;
    QList<DefinedName> definedNames;

    int definedNameIndex(QStringView name, QStringView scope) const;
    int resolveDefinedName(QStringView name, int sheet, QStringView qualifier = {}) const;
    QString validateDefinedName(const DefinedName &entry, int except = -1) const;
    bool setDefinedName(int index, DefinedName entry);
    bool removeDefinedName(int index);

    static Workbook blank();
    int sheetIndex(QStringView name) const;
    bool isSheetVisible(int index) const;
    bool ensureVisibleActiveSheet();
    bool setActiveSheet(int index);
    int addSheet(QString name = {});
    bool renameSheet(int index, const QString &name);
    bool deleteSheet(int index);
    bool moveSheet(int from, int to);
    bool setSheetVisibility(int index, Sheet::Visibility visibility);
    Sheet::ShiftResult shiftSheet(int index, Sheet::Axis axis, int first, int delta);
    QString nextSheetName() const;
    QString validateSheetName(const QString &name, int except = -1) const;
    const CellStyle &style(int index) const;
    int registerStyle(const CellStyle &style);
};

}
