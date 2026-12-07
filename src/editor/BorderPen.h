#pragma once

#include "model/Cell.h"

#include <QPen>

namespace hump {

inline QPen borderPen(const Border &border)
{
    const auto &line = border.line;
    const qreal width = line == u"thick" ? 3
        : line.startsWith(u"medium") || line == u"slantDashDot" ? 2
        : line == u"hair" ? 0.5 : 1;
    Qt::PenStyle pattern = Qt::SolidLine;
    if (line == u"dotted")
        pattern = Qt::DotLine;
    else if (line.contains(u"DashDotDot", Qt::CaseInsensitive))
        pattern = Qt::DashDotDotLine;
    else if (line.contains(u"DashDot", Qt::CaseInsensitive))
        pattern = Qt::DashDotLine;
    else if (line.contains(u"dash", Qt::CaseInsensitive))
        pattern = Qt::DashLine;
    const auto color = border.color.isValid() ? border.color : QColor(QStringLiteral("#344c43"));
    return QPen(color, width, pattern, Qt::FlatCap);
}

}
