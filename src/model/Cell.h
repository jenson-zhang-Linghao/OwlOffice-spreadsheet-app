#pragma once

#include <QColor>
#include <QList>
#include <QString>

namespace hump {

inline constexpr int MaxCellText = 32'767;

struct Value
{
    enum Type { Blank, Number, Text, Boolean, Error };
    Type type = Blank;
    double number = 0;
    QString text;

    static Value numeric(double number);
    static Value string(QString text);
    static Value boolean(bool value);
    static Value error(QString code);
    QString display() const;
    bool operator==(const Value &) const = default;
};

struct Border
{
    QString line;
    QColor color;
    bool operator==(const Border &) const = default;
};

struct CellStyle
{
    QString family;
    double pointSize = 11;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    QColor foreground;
    QColor background;
    Qt::AlignmentFlag horizontal = Qt::AlignmentFlag(0);
    Qt::AlignmentFlag vertical = Qt::AlignVCenter;
    bool wrap = false;
    QString numberFormat;
    Border top;
    Border right;
    Border bottom;
    Border left;
    bool doubleUnderline = false;
    int rotation = 0;
    int indent = 0;
    Border diagonal;
    bool diagonalUp = false;
    bool diagonalDown = false;
    bool explicitBold = false;
    int originalNumberFormatId = -1;
    int originalFormatIndex = -1;

    bool operator==(const CellStyle &) const = default;
};

struct CommentMention
{
    QString id;
    QString person;
    int start = 0;
    int length = 0;
    bool operator==(const CommentMention &) const = default;
};

struct ThreadedComment
{
    QString id;
    QString person;
    QString parent;
    QString date;
    QString text;
    bool resolved = false;
    QList<CommentMention> mentions;
    bool operator==(const ThreadedComment &) const = default;
};

struct Cell
{
    Value value;
    QString formula;
    Value savedResult;
    int style = 0;
    QString note;
    QString noteAuthor;
    QList<ThreadedComment> comments;
    QString entry() const;
    bool hasContent() const;
    bool operator==(const Cell &) const = default;
};

}
