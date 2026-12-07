#pragma once

#include "model/Cell.h"
#include "model/CellAddress.h"
#include "model/SheetChart.h"

#include <QImage>
#include <QList>
#include <QMap>
#include <QPoint>
#include <QSet>

namespace hump {

struct ConditionalFormat
{
    enum class Kind { Greater, Less, Between, Equal, Text, Duplicate, ColorScale };
    Range range;
    Kind kind = Kind::Greater;
    double first = 0;
    double second = 0;
    QString text;
    QColor fill{QStringLiteral("#fce0e4")};
    QColor foreground{QStringLiteral("#992037")};
    QColor low{QStringLiteral("#f8696b")};
    QColor middle{QStringLiteral("#ffeb84")};
    QColor high{QStringLiteral("#63be7b")};
    int originalDifferentialId = -1;
    bool usesOriginalDifferential(int count) const { return originalDifferentialId >= 0 && originalDifferentialId < count; }
    bool operator==(const ConditionalFormat &) const = default;
};

struct AutoFilter
{
    Range range;
    QMap<int, QSet<QString>> values;
    bool operator==(const AutoFilter &) const = default;
};

struct StyledTable
{
    Range range;
    QString name;
    QString theme;
    bool header = true;
    bool striped = true;
    bool operator==(const StyledTable &) const = default;
};

inline constexpr qint64 MaxPicturePixels = 12'000'000;
inline constexpr qint64 MaxWorkbookPicturePixels = 64'000'000;
inline constexpr int MinSheetZoom = 10;
inline constexpr int MaxSheetZoom = 400;

struct SheetPicture
{
    Address anchor;
    QPoint offset;
    QSize size;
    QString name;
    QImage image;
};

struct SheetPrintTitle
{
    Range range;
    bool rows;
};

struct SheetPrintSettings
{
    QMap<QString, QString> pageProperties;
    QMap<QString, QString> options;
    QMap<QString, QString> margins;
    QMap<QString, QString> setup;
    QByteArray printerSettings;
    QList<Range> areas;
    QList<SheetPrintTitle> titles;
};

struct Sheet
{
    explicit Sheet(QString name = {});

    QString name;
    QMap<int, int> columnWidths;
    QMap<int, int> rowHeights;
    QSet<int> hiddenColumns;
    QSet<int> hiddenRows;
    QMap<int, int> columnStyles;
    QMap<int, int> rowStyles;
    int defaultColumnWidth = 104;
    int defaultRowHeight = 26;
    enum Visibility { Visible, Hidden, VeryHidden };
    Visibility visibility = Visible;
    bool gridLines = true;
    bool headings = true;
    bool showFormulas = false;
    int zoom = 100;
    Address freeze{0, 0};
    QList<ConditionalFormat> conditionalFormats;
    AutoFilter filter;
    QList<StyledTable> tables;
    QList<SheetPicture> pictures;
    QList<SheetChart> charts;
    SheetPrintSettings print;

    Cell cell(Address address) const;
    const QMap<CellKey, Cell> &cells() const { return m_cells; }
    const QList<Range> &merges() const { return m_merges; }
    int inheritedStyle(Address address) const;
    void setCell(Address address, Cell value);
    const Range *mergeAt(Address address) const;
    bool intersectsMerge(Range range) const;
    Range expandThroughMerges(Range range) const;
    bool addMerge(Range range);
    enum class MergeResult { Merged, InvalidRange, Overlap, Occupied };
    MergeResult mergeCells(Range range);
    bool unmerge(Range range);
    Address anchor(Address address) const;
    Range usedRange() const;

    enum class Axis { Row, Column };
    enum class ShiftResult { Changed, InvalidRange, WouldOverflow, ReadOnly };
    ShiftResult shift(Axis axis, int first, int delta);
    enum class VisibilityResult { Changed, Unchanged, InvalidRange, WouldHideAll };
    VisibilityResult setHidden(Axis axis, int first, int last, bool hide);

private:
    QMap<CellKey, Cell> m_cells;
    QList<Range> m_merges;
};

template<typename Entry, typename Fn>
void forEachCell(const QMap<CellKey, Entry> &cells, Range range, Fn visit)
{
    if (!range.isValid())
        return;
    auto it = cells.lowerBound(range.first.key());
    const auto end = cells.cend();
    const auto last = range.last.key();
    while (it != end && it.key() <= last) {
        const Address address = Address::fromKey(it.key());
        if (address.column < range.first.column) {
            it = cells.lowerBound(Address{address.row, range.first.column}.key());
            continue;
        }
        if (address.column > range.last.column) {
            it = cells.lowerBound(Address{address.row + 1, range.first.column}.key());
            continue;
        }
        visit(address, it.value());
        ++it;
    }
}

template<typename Fn>
void forEachCell(const Sheet &sheet, Range range, Fn visit)
{
    forEachCell(sheet.cells(), range, visit);
}

}
