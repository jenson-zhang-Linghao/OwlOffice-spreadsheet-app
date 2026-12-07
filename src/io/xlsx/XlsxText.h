#pragma once

#include <QRegularExpression>

namespace hump::xlsx {
using namespace Qt::StringLiterals;

inline QString decodeExcelText(const QString &text)
{
    static const QRegularExpression escapes(u"_x([0-9a-fA-F]{4})_"_s);
    QString result;
    qsizetype offset = 0;
    auto matches = escapes.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(text).sliced(offset, match.capturedStart() - offset);
        result += QChar(ushort(match.capturedView(1).toUInt(nullptr, 16)));
        offset = match.capturedEnd();
    }
    result += QStringView(text).sliced(offset);
    return result;
}

inline QString encodeExcelText(const QString &text)
{
    static const QRegularExpression escapePrefix(u"_x[0-9a-fA-F]{4}_"_s);
    QString result;
    result.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text.at(i);
        if (c == u'_' && escapePrefix.match(text, i, QRegularExpression::NormalMatch,
                                           QRegularExpression::AnchorAtOffsetMatchOption).hasMatch()) {
            result += u"_x005F_"_s;
        } else if ((c.unicode() < 32 && c != u'\t' && c != u'\n') || c.unicode() >= 0xfffe) {
            result += u"_x%1_"_s.arg(uint(c.unicode()), 4, 16, QLatin1Char('0'));
        } else {
            result += c;
        }
    }
    return result;
}

}
