#include "io/xlsx/XlsxStyles.h"
#include "ui/UiLanguage.h"
#include "model/NumberFormat.h"

#include <QDomDocument>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

namespace hump::xlsx {
namespace {

constexpr QStringView LossyStyles = u"高级单元格样式";
constexpr QStringView UnsupportedFormats = u"部分 Excel 内置数字格式";

QString attr(const QDomElement &element, QAnyStringView name)
{
    return element.attribute(name.toString());
}

QDomElement child(const QDomElement &element, QAnyStringView name)
{
    const auto key = name.toString();
    for (auto item = element.firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        if (item.localName() == key || (item.localName().isEmpty() && item.tagName().section(u':', -1) == key))
            return item;
    }
    return {};
}

QList<QDomElement> elements(const QDomElement &parent)
{
    QList<QDomElement> result;
    for (auto item = parent.firstChildElement(); !item.isNull(); item = item.nextSiblingElement())
        result.append(item);
    return result;
}

bool inheritsFormat(const QDomElement &format, const QDomElement &base, QAnyStringView apply)
{
    const auto mode = attr(format, apply);
    return !base.isNull() && (mode == u"0" || mode == u"false");
}

int componentId(const QDomElement &format, const QDomElement &base, QAnyStringView key, QAnyStringView apply)
{
    const auto &source = inheritsFormat(format, base, apply) || !format.hasAttribute(key.toString()) ? base : format;
    return attr(source, key).toInt();
}

QDomElement effectiveAlignment(const QDomElement &format, const QDomElement &base)
{
    const auto alignment = child(format, u"alignment");
    if (inheritsFormat(format, base, u"applyAlignment") || (alignment.isNull() && !format.hasAttribute(u"applyAlignment"_s)))
        return child(base, u"alignment");
    return alignment;
}

bool enabled(const QDomElement &element)
{
    const auto value = attr(element, u"val");
    return !element.isNull() && value != u"0" && value != u"false";
}

QList<QColor> themeColors(const QByteArray &bytes)
{
    QList<QColor> colors{Qt::white, Qt::black, QColor(u"#e7e6e6"_s), QColor(u"#44546a"_s),
        QColor(u"#4472c4"_s), QColor(u"#ed7d31"_s), QColor(u"#a5a5a5"_s), QColor(u"#ffc000"_s),
        QColor(u"#5b9bd5"_s), QColor(u"#70ad47"_s), QColor(u"#0563c1"_s), QColor(u"#954f72"_s)};
    QDomDocument doc;
    if (!bytes.isEmpty() && doc.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing)) {
        const auto scheme = child(child(doc.documentElement(), u"themeElements"), u"clrScheme");
        constexpr const char16_t *names[]{u"lt1", u"dk1", u"lt2", u"dk2", u"accent1", u"accent2",
            u"accent3", u"accent4", u"accent5", u"accent6", u"hlink", u"folHlink"};
        for (int i = 0; i < int(std::size(names)); ++i) {
            const auto item = child(scheme, names[i]).firstChildElement();
            const auto hex = item.localName() == u"sysClr" ? attr(item, u"lastClr") : attr(item, u"val");
            if (hex.size() == 6)
                colors[i] = QColor(u'#' + hex);
        }
    }
    return colors;
}

QList<QColor> indexedColors(const QDomElement &root)
{
    constexpr const char *palette[] = {
        "000000","FFFFFF","FF0000","00FF00","0000FF","FFFF00","FF00FF","00FFFF",
        "000000","FFFFFF","FF0000","00FF00","0000FF","FFFF00","FF00FF","00FFFF",
        "800000","008000","000080","808000","800080","008080","C0C0C0","808080",
        "9999FF","993366","FFFFCC","CCFFFF","660066","FF8080","0066CC","CCCCFF",
        "000080","FF00FF","FFFF00","00FFFF","800080","800000","008080","0000FF",
        "00CCFF","CCFFFF","CCFFCC","FFFF99","99CCFF","FF99CC","CC99FF","FFCC99",
        "3366FF","33CCCC","99CC00","FFCC00","FF9900","FF6600","666699","969696",
        "003366","339966","003300","333300","993300","993366","333399","333333"
    };
    QList<QColor> result;
    for (const auto *hex : palette)
        result.append(QColor(u'#' + QString::fromLatin1(hex)));
    const auto custom = child(child(root, u"colors"), u"indexedColors");
    int index = 0;
    for (auto item = custom.firstChildElement(); !item.isNull(); item = item.nextSiblingElement(), ++index) {
        const auto color = QColor(u'#' + attr(item, u"rgb").right(6));
        if (index < result.size() && color.isValid())
            result[index] = color;
    }
    return result;
}

QColor readColor(const QDomElement &node, const QList<QColor> &theme, const QList<QColor> &indexed)
{
    QColor color;
    const auto rgb = attr(node, u"rgb");
    if (rgb.size() == 6 || rgb.size() == 8)
        color = QColor(u'#' + rgb.right(6));
    bool ok = false;
    const auto themeId = attr(node, u"theme").toInt(&ok);
    if (ok && themeId >= 0 && themeId < theme.size())
        color = theme.at(themeId);
    const auto index = attr(node, u"indexed").toInt(&ok);
    if (ok && index >= 0 && index < indexed.size())
        color = indexed.at(index);
    const auto tint = attr(node, u"tint").toDouble();
    if (color.isValid() && tint != 0) {
        float h, s, l;
        color.getHslF(&h, &s, &l);
        const auto lightness = tint < 0 ? l * (1 + tint) : l * (1 - tint) + tint;
        color.setHslF(h, s, float(qBound(0.0, lightness, 1.0)));
    }
    return color;
}

Qt::AlignmentFlag horizontal(const QString &value)
{
    if (value == u"left") return Qt::AlignLeft;
    if (value == u"center") return Qt::AlignHCenter;
    if (value == u"right") return Qt::AlignRight;
    if (value == u"justify") return Qt::AlignJustify;
    return Qt::AlignmentFlag(0);
}

Qt::AlignmentFlag vertical(const QString &value)
{
    if (value == u"top") return Qt::AlignTop;
    if (value == u"center") return Qt::AlignVCenter;
    return Qt::AlignBottom;
}

void writeFlag(QXmlStreamWriter &xml, const QString &name, bool condition)
{
    if (condition)
        xml.writeEmptyElement(name);
}

void writeAttribute(QXmlStreamWriter &xml, const QString &name, int value)
{
    xml.writeAttribute(name, QString::number(value));
}

void writeColor(QXmlStreamWriter &xml, const QString &name, const QColor &color)
{
    if (!color.isValid())
        return;
    xml.writeEmptyElement(name);
    xml.writeAttribute(u"rgb"_s, u"FF"_s + color.name().sliced(1).toUpper());
}

void writeBorder(QXmlStreamWriter &xml, const QString &side, const Border &border)
{
    xml.writeStartElement(side);
    if (!border.line.isEmpty()) {
        xml.writeAttribute(u"style"_s, border.line);
        writeColor(xml, u"color"_s, border.color);
    }
    xml.writeEndElement();
}

}

bool readStyles(const QByteArray &bytes, const QByteArray &themeBytes, Workbook &book,
                QList<CellStyle> &differential, QString &error)
{
    book.originalTheme = themeBytes;
    if (bytes.isEmpty())
        return true;
    QDomDocument document;
    const auto status = document.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing);
    if (!status || document.documentElement().localName() != u"styleSheet") {
        error = uiText(u"无法读取 XLSX 单元格样式。");
        return false;
    }
    const auto root = document.documentElement();
    const auto theme = themeColors(themeBytes);
    const auto indexed = indexedColors(root);
    for (auto item = child(root, u"dxfs").firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        CellStyle style;
        const auto font = child(item, u"font");
        const auto pattern = child(child(item, u"fill"), u"patternFill");
        style.foreground = readColor(child(font, u"color"), theme, indexed);
        style.background = readColor(child(pattern, u"fgColor"), theme, indexed);
        if (!style.background.isValid())
            style.background = readColor(child(pattern, u"bgColor"), theme, indexed);
        differential.append(std::move(style));
        if (!child(item, u"numFmt").isNull() || !child(item, u"border").isNull()
            || !child(item, u"alignment").isNull() || !child(font, u"b").isNull()
            || !child(font, u"i").isNull() || !child(font, u"u").isNull())
            book.compatibility.insert(uiText(u"高级条件格式样式"));
    }
    QMap<int, QString> formats;
    const auto numFmts = child(root, u"numFmts");
    for (auto item = numFmts.firstChildElement(); !item.isNull(); item = item.nextSiblingElement())
        formats.insert(attr(item, u"numFmtId").toInt(), attr(item, u"formatCode"));
    QList<CellStyle> fonts;
    const auto fontList = child(root, u"fonts");
    for (auto item = fontList.firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        CellStyle font;
        font.family = attr(child(item, u"name"), u"val");
        const auto size = attr(child(item, u"sz"), u"val").toDouble();
        if (size >= 1 && size <= 409)
            font.pointSize = size;
        font.bold = enabled(child(item, u"b"));
        font.explicitBold = !child(item, u"b").isNull();
        font.italic = enabled(child(item, u"i"));
        const auto underline = child(item, u"u");
        font.underline = enabled(underline) && attr(underline, u"val") != u"none";
        font.strike = enabled(child(item, u"strike"));
        font.foreground = readColor(child(item, u"color"), theme, indexed);
        const auto underlineKind = attr(underline, u"val");
        font.doubleUnderline = underlineKind == u"double";
        if (!child(item, u"vertAlign").isNull() || !child(item, u"outline").isNull()
            || !child(item, u"shadow").isNull() || (!underlineKind.isEmpty() && underlineKind != u"single"
                && underlineKind != u"double" && underlineKind != u"none"))
            book.compatibility.insert(uiText(LossyStyles));
        fonts.append(std::move(font));
    }
    QList<QColor> fills;
    for (auto item = child(root, u"fills").firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        const auto pattern = child(item, u"patternFill");
        const auto type = attr(pattern, u"patternType");
        if (!child(item, u"gradientFill").isNull()
            || (!type.isEmpty() && type != u"none" && type != u"solid" && type != u"gray125"))
            book.compatibility.insert(uiText(LossyStyles));
        fills.append(type == u"solid" ? readColor(child(pattern, u"fgColor"), theme, indexed) : QColor{});
    }
    struct Sides { Border top; Border right; Border bottom; Border left; Border diagonal; bool up = false; bool down = false; };
    QList<Sides> borders;
    const auto borderSide = [&](const QDomElement &border, QAnyStringView side) {
        const auto element = child(border, side);
        return Border{attr(element, u"style"), readColor(child(element, u"color"), theme, indexed)};
    };
    for (auto item = child(root, u"borders").firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        if (!attr(child(item, u"horizontal"), u"style").isEmpty()
            || !attr(child(item, u"vertical"), u"style").isEmpty())
            book.compatibility.insert(uiText(LossyStyles));
        const auto up = attr(item, u"diagonalUp");
        const auto down = attr(item, u"diagonalDown");
        borders.append({borderSide(item, u"top"), borderSide(item, u"right"), borderSide(item, u"bottom"),
                        borderSide(item, u"left"), borderSide(item, u"diagonal"), up == u"1" || up == u"true",
                        down == u"1" || down == u"true"});
    }

    const auto styleList = child(root, u"cellXfs");
    if (styleList.firstChildElement().isNull())
        return true;
    const auto namedFormats = elements(child(root, u"cellStyleXfs"));
    book.originalStyleSheet = bytes;
    book.styles.clear();
    for (auto item = styleList.firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        const auto namedId = attr(item, u"xfId").toInt();
        const auto named = namedFormats.value(namedId);
        auto style = fonts.value(componentId(item, named, u"fontId", u"applyFont"));
        style.originalFormatIndex = int(book.styles.size());
        style.vertical = Qt::AlignBottom;
        style.background = fills.value(componentId(item, named, u"fillId", u"applyFill"));
        const auto sides = borders.value(componentId(item, named, u"borderId", u"applyBorder"));
        style.top = sides.top;
        style.right = sides.right;
        style.bottom = sides.bottom;
        style.left = sides.left;
        style.diagonal = sides.diagonal;
        style.diagonalUp = sides.up;
        style.diagonalDown = sides.down;
        const auto formatId = componentId(item, named, u"numFmtId", u"applyNumberFormat");
        style.numberFormat = formats.value(formatId, builtinNumberFormat(formatId));
        if (formatId > 0 && !formats.contains(formatId) && !style.numberFormat.isEmpty()
            && builtinNumberFormatId(style.numberFormat) != formatId)
            style.originalNumberFormatId = formatId;
        if (formatId > 0 && style.numberFormat.isEmpty())
            book.compatibility.insert(uiText(UnsupportedFormats));
        const auto alignment = effectiveAlignment(item, named);
        const auto h = attr(alignment, u"horizontal");
        style.horizontal = horizontal(h);
        style.vertical = vertical(attr(alignment, u"vertical"));
        const auto wrap = attr(alignment, u"wrapText");
        style.wrap = wrap == u"1" || wrap == u"true";
        const auto rotation = attr(alignment, u"textRotation").toInt();
        if (rotation == 255 || (rotation >= 0 && rotation <= 180))
            style.rotation = rotation > 90 && rotation != 255 ? 90 - rotation : rotation;
        style.indent = qBound(0, attr(alignment, u"indent").toInt(), 250);
        if (attr(alignment, u"readingOrder").toInt()
            || attr(alignment, u"shrinkToFit") == u"1"
            || (!h.isEmpty() && h != u"general" && !style.horizontal)
            || (namedId > 0 && named.isNull()))
            book.compatibility.insert(uiText(LossyStyles));
        book.styles.append(std::move(style));
    }
    return true;
}

namespace {

QByteArray writeNativeStyles(const Workbook &book, qsizetype firstStyle, int originalDifferentialCount)
{
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.writeStartDocument();
    xml.writeStartElement(u"styleSheet"_s);
    xml.writeDefaultNamespace(SpreadsheetNs);
    QMap<QString, int> custom;
    QList<int> formatIds;
    const auto styles = book.styles.mid(firstStyle);
    for (const auto &style : styles) {
        const auto originalId = style.originalNumberFormatId;
        int id = originalId > 0 && builtinNumberFormat(originalId) == style.numberFormat
            ? originalId : builtinNumberFormatId(style.numberFormat);
        if (id < 0) {
            if (!custom.contains(style.numberFormat))
                custom.insert(style.numberFormat, 164 + int(custom.size()));
            id = custom.value(style.numberFormat);
        }
        formatIds.append(id);
    }
    if (!custom.isEmpty()) {
        xml.writeStartElement(u"numFmts"_s);
        writeAttribute(xml, u"count"_s, int(custom.size()));
        for (auto it = custom.cbegin(); it != custom.cend(); ++it) {
            xml.writeEmptyElement(u"numFmt"_s);
            writeAttribute(xml, u"numFmtId"_s, it.value());
            xml.writeAttribute(u"formatCode"_s, it.key());
        }
        xml.writeEndElement();
    }

    xml.writeStartElement(u"fonts"_s);
    writeAttribute(xml, u"count"_s, int(styles.size()));
    for (const auto &style : styles) {
        xml.writeStartElement(u"font"_s);
        if (style.bold || style.explicitBold) {
            xml.writeEmptyElement(u"b"_s);
            if (!style.bold)
                xml.writeAttribute(u"val"_s, u"0");
        }
        writeFlag(xml, u"i"_s, style.italic);
        if (style.underline || style.doubleUnderline) {
            xml.writeEmptyElement(u"u"_s);
            if (style.doubleUnderline)
                xml.writeAttribute(u"val"_s, u"double");
        }
        writeFlag(xml, u"strike"_s, style.strike);
        xml.writeEmptyElement(u"sz"_s);
        xml.writeAttribute(u"val"_s, QString::number(style.pointSize));
        writeColor(xml, u"color"_s, style.foreground);
        xml.writeEmptyElement(u"name"_s);
        xml.writeAttribute(u"val"_s, style.family.isEmpty() ? u"Calibri"_s : style.family);
        xml.writeEndElement();
    }
    xml.writeEndElement();

    xml.writeStartElement(u"fills"_s);
    writeAttribute(xml, u"count"_s, 2 + int(styles.size()));
    for (const auto pattern : {u"none", u"gray125"}) {
        xml.writeStartElement(u"fill"_s);
        xml.writeEmptyElement(u"patternFill"_s);
        xml.writeAttribute(u"patternType"_s, pattern);
        xml.writeEndElement();
    }
    for (const auto &style : styles) {
        xml.writeStartElement(u"fill"_s);
        xml.writeStartElement(u"patternFill"_s);
        xml.writeAttribute(u"patternType"_s, style.background.isValid() ? u"solid" : u"none");
        writeColor(xml, u"fgColor"_s, style.background);
        xml.writeEndElement();
        xml.writeEndElement();
    }
    xml.writeEndElement();

    xml.writeStartElement(u"borders"_s);
    writeAttribute(xml, u"count"_s, int(styles.size()));
    for (const auto &style : styles) {
        xml.writeStartElement(u"border"_s);
        if (style.diagonalUp) xml.writeAttribute(u"diagonalUp"_s, u"1");
        if (style.diagonalDown) xml.writeAttribute(u"diagonalDown"_s, u"1");
        writeBorder(xml, u"left"_s, style.left);
        writeBorder(xml, u"right"_s, style.right);
        writeBorder(xml, u"top"_s, style.top);
        writeBorder(xml, u"bottom"_s, style.bottom);
        writeBorder(xml, u"diagonal"_s, style.diagonal);
        xml.writeEndElement();
    }
    xml.writeEndElement();

    xml.writeStartElement(u"cellStyleXfs"_s);
    writeAttribute(xml, u"count"_s, 1);
    xml.writeEmptyElement(u"xf"_s);
    for (const auto key : {u"numFmtId", u"fontId", u"fillId", u"borderId"})
        xml.writeAttribute(key, u"0");
    xml.writeEndElement();

    xml.writeStartElement(u"cellXfs"_s);
    writeAttribute(xml, u"count"_s, int(styles.size()));
    for (int i = 0; i < styles.size(); ++i) {
        const auto &style = styles.at(i);
        xml.writeStartElement(u"xf"_s);
        writeAttribute(xml, u"numFmtId"_s, formatIds.at(i));
        writeAttribute(xml, u"fontId"_s, i);
        writeAttribute(xml, u"fillId"_s, style.background.isValid() ? i + 2 : 0);
        writeAttribute(xml, u"borderId"_s, i);
        xml.writeAttribute(u"xfId"_s, u"0");
        for (const auto key : {u"applyNumberFormat", u"applyFont", u"applyFill", u"applyBorder", u"applyAlignment"})
            xml.writeAttribute(key, u"1");
        xml.writeEmptyElement(u"alignment"_s);
        if (style.horizontal) {
            QStringView horizontal;
            switch (style.horizontal) {
            case Qt::AlignLeft: horizontal = u"left"; break;
            case Qt::AlignHCenter: horizontal = u"center"; break;
            case Qt::AlignRight: horizontal = u"right"; break;
            case Qt::AlignJustify: horizontal = u"justify"; break;
            default: horizontal = u"general"; break;
            }
            xml.writeAttribute(u"horizontal"_s, horizontal);
        }
        xml.writeAttribute(u"vertical"_s, style.vertical == Qt::AlignTop ? u"top"
            : style.vertical == Qt::AlignBottom ? u"bottom" : u"center");
        if (style.wrap)
            xml.writeAttribute(u"wrapText"_s, u"1");
        if (style.rotation)
            writeAttribute(xml, u"textRotation"_s, style.rotation < 0 ? 90 - style.rotation : style.rotation);
        if (style.indent)
            writeAttribute(xml, u"indent"_s, style.indent);
        xml.writeEndElement();
    }
    xml.writeEndElement();
    xml.writeStartElement(u"cellStyles"_s);
    xml.writeAttribute(u"count"_s, u"1");
    xml.writeEmptyElement(u"cellStyle"_s);
    xml.writeAttribute(u"name"_s, u"Normal");
    xml.writeAttribute(u"xfId"_s, u"0");
    xml.writeAttribute(u"builtinId"_s, u"0");
    xml.writeEndElement();
    int ruleCount = 0;
    for (const auto &sheet : book.sheets) {
        for (const auto &rule : sheet.conditionalFormats)
            ruleCount += rule.kind != ConditionalFormat::Kind::ColorScale && !rule.usesOriginalDifferential(originalDifferentialCount);
    }
    if (ruleCount) {
        xml.writeStartElement(u"dxfs"_s);
        writeAttribute(xml, u"count"_s, ruleCount);
        for (const auto &sheet : book.sheets) {
            for (const auto &rule : sheet.conditionalFormats) {
                if (rule.kind == ConditionalFormat::Kind::ColorScale || rule.usesOriginalDifferential(originalDifferentialCount))
                    continue;
                xml.writeStartElement(u"dxf"_s);
                if (rule.foreground.isValid()) {
                    xml.writeStartElement(u"font"_s);
                    writeColor(xml, u"color"_s, rule.foreground);
                    xml.writeEndElement();
                }
                if (rule.fill.isValid()) {
                    xml.writeStartElement(u"fill"_s);
                    xml.writeStartElement(u"patternFill"_s);
                    writeColor(xml, u"bgColor"_s, rule.fill);
                    xml.writeEndElement();
                    xml.writeEndElement();
                }
                xml.writeEndElement();
            }
        }
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return data;
}

QString qualifiedStyleName(const QDomDocument &document, const QString &name)
{
    const auto rootName = document.documentElement().tagName();
    return rootName.left(rootName.lastIndexOf(u':') + 1) + name;
}

QDomElement copyNativeElement(QDomDocument &document, const QDomElement &element)
{
    auto copy = document.createElement(qualifiedStyleName(document, element.tagName()));
    const auto attributes = element.attributes();
    for (int i = 0; i < attributes.count(); ++i) {
        const auto attribute = attributes.item(i).toAttr();
        copy.setAttribute(attribute.name(), attribute.value());
    }
    for (auto node = element.firstChildElement(); !node.isNull(); node = node.nextSiblingElement())
        copy.appendChild(copyNativeElement(document, node));
    return copy;
}

QDomElement styleTable(QDomDocument &document, const QString &name)
{
    auto root = document.documentElement();
    auto table = child(root, name);
    if (!table.isNull())
        return table;
    static const QStringList order{u"numFmts"_s, u"fonts"_s, u"fills"_s, u"borders"_s, u"cellStyleXfs"_s,
        u"cellXfs"_s, u"cellStyles"_s, u"dxfs"_s, u"tableStyles"_s, u"colors"_s, u"extLst"_s};
    table = document.createElement(qualifiedStyleName(document, name));
    const auto position = order.indexOf(name);
    for (auto item = root.firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        if (order.indexOf(item.tagName().section(u':', -1)) > position) {
            root.insertBefore(table, item);
            return table;
        }
    }
    root.appendChild(table);
    return table;
}

QDomElement updatedFont(QDomDocument &document, const QDomElement &original, const QDomElement &generated,
                        const CellStyle &before, const CellStyle &after)
{
    if (original.isNull())
        return copyNativeElement(document, generated);
    auto font = original.cloneNode(true).toElement();
    const auto update = [&](QStringView tag, bool changed) {
        if (!changed)
            return;
        const auto source = child(generated, tag);
        const auto old = child(font, tag);
        if (source.isNull()) {
            if (!old.isNull())
                font.removeChild(old);
        } else if (old.isNull()) {
            font.appendChild(copyNativeElement(document, source));
        } else {
            font.replaceChild(copyNativeElement(document, source), old);
        }
    };
    update(u"name", before.family != after.family);
    if (before.family != after.family) {
        const auto scheme = child(font, u"scheme");
        if (!scheme.isNull())
            font.removeChild(scheme);
    }
    update(u"sz", before.pointSize != after.pointSize);
    update(u"b", before.bold != after.bold || before.explicitBold != after.explicitBold);
    update(u"i", before.italic != after.italic);
    update(u"strike", before.strike != after.strike);
    update(u"u", before.underline != after.underline || before.doubleUnderline != after.doubleUnderline);
    update(u"color", before.foreground != after.foreground);
    return font;
}

void mergeCellFormats(QDomDocument &document, const QDomElement &generated, const Workbook &book)
{
    auto formats = child(document.documentElement(), u"cellXfs");
    const auto originals = elements(formats);
    const auto additions = elements(child(generated, u"cellXfs"));
    if (additions.isEmpty())
        return;
    auto fonts = styleTable(document, u"fonts"_s);
    auto fills = styleTable(document, u"fills"_s);
    auto borders = styleTable(document, u"borders"_s);
    const auto sourceFonts = elements(fonts);
    const auto nativeFonts = elements(child(generated, u"fonts"));
    const auto nativeFills = elements(child(generated, u"fills"));
    const auto nativeBorders = elements(child(generated, u"borders"));
    const auto named = elements(child(document.documentElement(), u"cellStyleXfs"));
    auto fontCount = sourceFonts.size();
    auto fillCount = elements(fills).size();
    auto borderCount = elements(borders).size();

    const auto numFmts = child(document.documentElement(), u"numFmts");
    const auto sourceNumbers = elements(numFmts);
    QMap<QString, int> numberIds;
    QSet<int> usedIds;
    for (const auto &format : sourceNumbers) {
        const int id = attr(format, u"numFmtId").toInt();
        numberIds.insert(attr(format, u"formatCode"), id);
        usedIds.insert(id);
    }
    QMap<int, int> remappedNumbers;
    int id = 164;
    auto numberCount = sourceNumbers.size();
    for (const auto &format : elements(child(generated, u"numFmts"))) {
        const auto code = attr(format, u"formatCode");
        if (!numberIds.contains(code)) {
            while (usedIds.contains(id))
                ++id;
            numberIds.insert(code, id++);
            auto numbers = styleTable(document, u"numFmts"_s);
            auto copy = copyNativeElement(document, format);
            copy.setAttribute(u"numFmtId"_s, numberIds.value(code));
            numbers.appendChild(copy);
            numbers.setAttribute(u"count"_s, ++numberCount);
        }
        remappedNumbers.insert(attr(format, u"numFmtId").toInt(), numberIds.value(code));
    }

    for (qsizetype i = 0; i < additions.size(); ++i) {
        const auto &style = book.styles.at(originals.size() + i);
        const auto originalIndex = style.originalFormatIndex;
        const auto original = originals.value(originalIndex);
        const auto &fresh = additions.at(i);
        const bool fromSource = !original.isNull();
        const auto base = named.value(attr(original, u"xfId").toInt());
        const auto &before = book.style(originalIndex);
        auto next = fromSource ? original.cloneNode(true).toElement() : copyNativeElement(document, fresh);
        const auto apply = [&](const QString &component, const QString &flag, qint64 index) {
            next.setAttribute(component, index);
            next.setAttribute(flag, 1);
        };
        if (!fromSource || style.numberFormat != before.numberFormat || style.originalNumberFormatId != before.originalNumberFormatId) {
            const int generatedId = attr(fresh, u"numFmtId").toInt();
            apply(u"numFmtId"_s, u"applyNumberFormat"_s, remappedNumbers.value(generatedId, generatedId));
        }
        const auto fontFields = [](const CellStyle &item) {
            return std::tie(item.family, item.pointSize, item.bold, item.explicitBold, item.italic,
                            item.underline, item.doubleUnderline, item.strike, item.foreground);
        };
        if (!fromSource || fontFields(style) != fontFields(before)) {
            const int oldFont = componentId(original, base, u"fontId", u"applyFont");
            fonts.appendChild(updatedFont(document, fromSource ? sourceFonts.value(oldFont) : QDomElement{},
                                          nativeFonts.at(i), before, style));
            apply(u"fontId"_s, u"applyFont"_s, fontCount++);
        }
        if (!fromSource || style.background != before.background) {
            fills.appendChild(copyNativeElement(document, nativeFills.at(i + 2)));
            apply(u"fillId"_s, u"applyFill"_s, fillCount++);
        }
        const auto borderFields = [](const CellStyle &item) {
            return std::tie(item.left, item.right, item.top, item.bottom, item.diagonal, item.diagonalUp, item.diagonalDown);
        };
        if (!fromSource || borderFields(style) != borderFields(before)) {
            borders.appendChild(copyNativeElement(document, nativeBorders.at(i)));
            apply(u"borderId"_s, u"applyBorder"_s, borderCount++);
        }
        const auto alignment = [](const CellStyle &item) {
            return std::tie(item.horizontal, item.vertical, item.wrap, item.rotation, item.indent);
        };
        if (fromSource && alignment(style) != alignment(before)) {
            const auto raw = effectiveAlignment(original, base);
            auto align = raw.isNull() ? document.createElement(qualifiedStyleName(document, u"alignment"_s))
                                      : raw.cloneNode(true).toElement();
            const auto generatedAlignment = child(fresh, u"alignment");
            const auto patch = [&](const QString &name, bool changed) {
                if (!changed)
                    return;
                if (generatedAlignment.hasAttribute(name))
                    align.setAttribute(name, generatedAlignment.attribute(name));
                else
                    align.removeAttribute(name);
            };
            patch(u"horizontal"_s, before.horizontal != style.horizontal);
            patch(u"vertical"_s, before.vertical != style.vertical);
            patch(u"wrapText"_s, before.wrap != style.wrap);
            patch(u"textRotation"_s, before.rotation != style.rotation);
            patch(u"indent"_s, before.indent != style.indent);
            const auto old = child(next, u"alignment");
            if (old.isNull())
                next.insertBefore(align, next.firstChildElement());
            else
                next.replaceChild(align, old);
            next.setAttribute(u"applyAlignment"_s, 1);
        }
        formats.appendChild(next);
    }
    formats.setAttribute(u"count"_s, originals.size() + additions.size());
    fonts.setAttribute(u"count"_s, fontCount);
    fills.setAttribute(u"count"_s, fillCount);
    borders.setAttribute(u"count"_s, borderCount);
}

}

QByteArray writeStyles(const Workbook &book, int &originalDifferentialCount, QString &error)
{
    originalDifferentialCount = 0;
    if (book.originalStyleSheet.isEmpty())
        return writeNativeStyles(book, 0, 0);

    // Keep the original prefixes and declarations, including prefixes named in mc:Ignorable.
    QDomDocument original;
    if (!original.setContent(book.originalStyleSheet)) {
        error = uiText(u"无法保留原工作簿的单元格样式。");
        return {};
    }
    const auto root = original.documentElement();
    const auto cellCount = elements(child(root, u"cellXfs")).size();
    if (cellCount > book.styles.size()) {
        error = uiText(u"原工作簿的样式索引不一致。");
        return {};
    }
    originalDifferentialCount = int(elements(child(root, u"dxfs")).size());
    const bool hasNewDifferentials = std::ranges::any_of(book.sheets, [&](const Sheet &sheet) {
        return std::ranges::any_of(sheet.conditionalFormats, [&](const ConditionalFormat &rule) {
            return rule.kind != ConditionalFormat::Kind::ColorScale && !rule.usesOriginalDifferential(originalDifferentialCount);
        });
    });
    if (cellCount == book.styles.size() && !hasNewDifferentials)
        return book.originalStyleSheet;

    QDomDocument generated;
    if (!generated.setContent(writeNativeStyles(book, cellCount, originalDifferentialCount))) {
        error = uiText(u"无法写入新增的工作簿样式。");
        return {};
    }
    mergeCellFormats(original, generated.documentElement(), book);
    if (hasNewDifferentials) {
        auto styles = styleTable(original, u"dxfs"_s);
        const auto additions = elements(child(generated.documentElement(), u"dxfs"));
        for (const auto &style : additions)
            styles.appendChild(copyNativeElement(original, style));
        styles.setAttribute(u"count"_s, originalDifferentialCount + additions.size());
    }
    return original.toByteArray(-1);
}

}
