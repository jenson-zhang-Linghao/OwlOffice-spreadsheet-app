#include "io/xls/XlsStyles.h"
#include "model/NumberFormat.h"

#include <array>

using namespace Qt::StringLiterals;

namespace hump::xls {
namespace {

constexpr std::array<QRgb, 64> Palette{
    0x000000,0xffffff,0xff0000,0x00ff00,0x0000ff,0xffff00,0xff00ff,0x00ffff,
    0x000000,0xffffff,0xff0000,0x00ff00,0x0000ff,0xffff00,0xff00ff,0x00ffff,
    0x800000,0x008000,0x000080,0x808000,0x800080,0x008080,0xc0c0c0,0x808080,
    0x9999ff,0x993366,0xffffcc,0xccffff,0x660066,0xff8080,0x0066cc,0xccccff,
    0x000080,0xff00ff,0xffff00,0x00ffff,0x800080,0x800000,0x008080,0x0000ff,
    0x00ccff,0xccffff,0xccffcc,0xffff99,0x99ccff,0xff99cc,0xcc99ff,0xffcc99,
    0x3366ff,0x33cccc,0x99cc00,0xffcc00,0xff9900,0xff6600,0x666699,0x969696,
    0x003366,0x339966,0x003300,0x333300,0x993300,0x993366,0x333399,0x333333,
};
constexpr std::array<QStringView, 14> Lines{u"", u"thin", u"medium", u"dashed", u"dotted", u"thick",
    u"double", u"hair", u"mediumDashed", u"dashDot", u"mediumDashDot", u"dashDotDot", u"mediumDashDotDot", u"slantDashDot"};

}

void Styles::read(const Record &record)
{
    const auto &bytes = record.data;
    switch (record.id) {
    case 0x0031: m_fonts.append(bytes); break;
    case 0x041e: {
        qsizetype offset = 4;
        m_formats.insert(bytes.word(0), bytes.string(offset, bytes.word(2)));
        break;
    }
    case 0x00e0: m_frames.append(bytes); break;
    case 0x0092: {
        const auto count = bytes.word(0);
        if (count > 56)
            throw InvalidRecord{};
        m_palette.clear();
        for (int index = 0; index < count; ++index) {
            const auto offset = 2 + index * 4;
            m_palette.append(QColor(bytes.byte(offset), bytes.byte(offset + 1), bytes.byte(offset + 2)));
        }
        break;
    }
    }
}

QColor Styles::color(int index) const
{
    if (index >= 8 && index - 8 < m_palette.size())
        return m_palette.at(index - 8);
    return index >= 0 && index < int(Palette.size()) ? QColor::fromRgb(Palette[size_t(index)]) : QColor{};
}

CellStyle Styles::convert(const BinaryView &frame) const
{
    CellStyle style;
    const int fontIndex = frame.word(0);
    const int index = fontIndex > 4 ? fontIndex - 1 : fontIndex;
    if (fontIndex != 4 && index < m_fonts.size()) {
        const auto &font = m_fonts.at(index);
        qsizetype offset = 15;
        style.family = font.string(offset, font.byte(14));
        const auto pointSize = font.word(0);
        if (pointSize > 0)
            style.pointSize = pointSize / 20.0;
        style.bold = font.word(6) >= 700;
        style.italic = font.word(2) & 2;
        style.strike = font.word(2) & 8;
        const auto underline = font.byte(10);
        style.underline = underline != 0;
        style.doubleUnderline = underline == 2 || underline == 0x22;
        style.foreground = color(font.word(4));
    }
    const auto format = frame.word(2);
    style.numberFormat = m_formats.value(format, builtinNumberFormat(format));
    if (format > 0 && format < 164 && !style.numberFormat.isEmpty() && !m_formats.contains(format))
        style.originalNumberFormatId = format;

    const auto align = frame.byte(6);
    switch (align & 7) {
    case 1: style.horizontal = Qt::AlignLeft; break;
    case 2: case 6: style.horizontal = Qt::AlignHCenter; break;
    case 3: style.horizontal = Qt::AlignRight; break;
    case 5: case 7: style.horizontal = Qt::AlignJustify; break;
    }
    switch ((align >> 4) & 7) {
    case 0: style.vertical = Qt::AlignTop; break;
    case 2: style.vertical = Qt::AlignBottom; break;
    }
    style.wrap = align & 8;
    style.rotation = frame.byte(7);
    style.indent = frame.byte(8) & 15;
    const auto borders = frame.dword(10);
    const auto fill = frame.dword(14);
    const auto border = [&](quint32 kind, quint32 palette) -> Border {
        return kind && kind < Lines.size() ? Border{Lines[kind].toString(), color(int(palette))}
                                           : Border{};
    };
    style.left = border(borders & 15, (borders >> 16) & 127);
    style.right = border((borders >> 4) & 15, (borders >> 23) & 127);
    style.top = border((borders >> 8) & 15, fill & 127);
    style.bottom = border((borders >> 12) & 15, (fill >> 7) & 127);
    style.diagonal = border((fill >> 21) & 15, (fill >> 14) & 127);
    style.diagonalDown = !style.diagonal.line.isEmpty() && (borders & 0x40000000u);
    style.diagonalUp = !style.diagonal.line.isEmpty() && (borders & 0x80000000u);
    if (fill >> 26)
        style.background = color(frame.word(18) & 127);
    return style;
}

int Styles::cell(int index, Workbook &book)
{
    if (m_frames.isEmpty())
        return 0;
    if (index < 0 || index >= m_frames.size())
        throw InvalidRecord{};
    const auto cached = m_indices.constFind(index);
    if (cached != m_indices.cend())
        return cached.value();
    const auto style = book.registerStyle(convert(m_frames.at(index)));
    m_indices.insert(index, style);
    return style;
}

}
