#include "io/xlsx/XlsxPictures.h"
#include "ui/UiLanguage.h"
#include "io/xlsx/XlsxCharts.h"
#include "io/xlsx/XlsxStyles.h"

#include <QBuffer>
#include <QDomDocument>
#include <QImageReader>
#include <QXmlStreamWriter>

using namespace Qt::StringLiterals;

namespace hump::xlsx {
namespace {

constexpr qint64 EmuPerPixel = 9525;
constexpr auto DrawingNs = u"http://schemas.openxmlformats.org/drawingml/2006/spreadsheetDrawing";
constexpr auto ArtNs = u"http://schemas.openxmlformats.org/drawingml/2006/main";

QDomElement child(const QDomElement &parent, QStringView name)
{
    for (auto item = parent.firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
        if (item.localName() == name)
            return item;
    }
    return {};
}

int pixels(const QString &value)
{
    bool ok = false;
    const auto emu = value.toLongLong(&ok);
    return ok && emu >= 0 && emu <= 1'000'000 * EmuPerPixel
        ? int((emu + EmuPerPixel / 2) / EmuPerPixel) : -1;
}

bool plainPicture(const QDomElement &picture, const QDomElement &fill)
{
    const auto style = child(picture, u"spPr");
    const auto geometry = child(style, u"prstGeom");
    const auto transform = child(style, u"xfrm");
    const auto emptyOrZero = [&](const QString &name) {
        const auto value = transform.attribute(name);
        return value.isEmpty() || value == u"0" || value == u"false";
    };
    const auto crop = child(fill, u"srcRect");
    const auto stretch = child(fill, u"stretch");
    const auto blip = child(fill, u"blip");
    const auto line = child(style, u"ln");
    return child(picture, u"style").isNull() && child(fill, u"tile").isNull()
        && (crop.isNull() || crop.attributes().isEmpty())
        && child(stretch, u"fillRect").attributes().isEmpty()
        && blip.firstChildElement().isNull()
        && (geometry.isNull() || geometry.attribute(u"prst"_s) == u"rect")
        && child(style, u"custGeom").isNull() && (line.isNull() || !child(line, u"noFill").isNull())
        && child(style, u"effectLst").isNull() && child(style, u"effectDag").isNull()
        && emptyOrZero(u"rot"_s) && emptyOrZero(u"flipH"_s) && emptyOrZero(u"flipV"_s);
}

void extent(QXmlStreamWriter &xml, const QString &tag, QSize size)
{
    xml.writeEmptyElement(tag);
    xml.writeAttribute(u"cx"_s, QString::number(size.width() * EmuPerPixel));
    xml.writeAttribute(u"cy"_s, QString::number(size.height() * EmuPerPixel));
}

Address anchorCell(const QDomElement &marker)
{
    bool validRow = false;
    bool validColumn = false;
    const Address cell{child(marker, u"row").text().toInt(&validRow), child(marker, u"col").text().toInt(&validColumn)};
    return validRow && validColumn ? cell : Address{};
}

QPoint anchorOffset(const QDomElement &marker)
{
    return {pixels(child(marker, u"colOff").text()), pixels(child(marker, u"rowOff").text())};
}

qint64 sectionDistance(const QMap<int, int> &sizes, const QSet<int> &hidden, int base, int first, int last)
{
    qint64 distance = qint64(last - first) * base;
    for (auto it = sizes.lowerBound(first); it != sizes.cend() && it.key() < last; ++it)
        distance += it.value() - base;
    for (const int section : hidden) {
        if (section >= first && section < last)
            distance -= sizes.value(section, base);
    }
    return distance;
}

QSize drawingSize(const Sheet &sheet, const QDomElement &anchor, Address first, QPoint offset)
{
    if (anchor.localName() == u"oneCellAnchor") {
        const auto ext = child(anchor, u"ext");
        return {pixels(ext.attribute(u"cx"_s)), pixels(ext.attribute(u"cy"_s))};
    }
    if (anchor.localName() != u"twoCellAnchor")
        return {};
    if (anchor.attribute(u"editAs"_s) == u"oneCell") {
        const auto picture = child(anchor, u"pic");
        const auto ext = child(child(child(picture, u"spPr"), u"xfrm"), u"ext");
        const QSize size(pixels(ext.attribute(u"cx"_s)), pixels(ext.attribute(u"cy"_s)));
        if (!size.isEmpty())
            return size;
    }
    const auto to = child(anchor, u"to");
    const auto last = anchorCell(to);
    const auto endOffset = anchorOffset(to);
    if (!last.isValid() || last.row < first.row || last.column < first.column || endOffset.x() < 0 || endOffset.y() < 0)
        return {};
    const auto w = sectionDistance(sheet.columnWidths, sheet.hiddenColumns, sheet.defaultColumnWidth, first.column, last.column)
        + endOffset.x() - offset.x();
    const auto h = sectionDistance(sheet.rowHeights, sheet.hiddenRows, sheet.defaultRowHeight, first.row, last.row)
        + endOffset.y() - offset.y();
    return w > 0 && w <= 1'000'000 && h > 0 && h <= 1'000'000 ? QSize(int(w), int(h)) : QSize{};
}

void startAnchor(QXmlStreamWriter &xml, Address anchor, QPoint offset, QSize size)
{
    xml.writeStartElement(u"xdr:oneCellAnchor"_s);
    xml.writeStartElement(u"xdr:from"_s);
    xml.writeTextElement(u"xdr:col"_s, QString::number(anchor.column));
    xml.writeTextElement(u"xdr:colOff"_s, QString::number(offset.x() * EmuPerPixel));
    xml.writeTextElement(u"xdr:row"_s, QString::number(anchor.row));
    xml.writeTextElement(u"xdr:rowOff"_s, QString::number(offset.y() * EmuPerPixel));
    xml.writeEndElement();
    extent(xml, u"xdr:ext"_s, size);
}

void writeChartAnchor(QXmlStreamWriter &xml, const SheetChart &chart, const QString &id)
{
    startAnchor(xml, chart.anchor, chart.offset, chart.size);
    xml.writeStartElement(u"xdr:graphicFrame"_s);
    xml.writeAttribute(u"macro"_s, u"");
    xml.writeStartElement(u"xdr:nvGraphicFramePr"_s);
    xml.writeEmptyElement(u"xdr:cNvPr"_s);
    xml.writeAttribute(u"id"_s, id);
    xml.writeAttribute(u"name"_s, u"Chart %1"_s.arg(id));
    xml.writeEmptyElement(u"xdr:cNvGraphicFramePr"_s);
    xml.writeEndElement();
    xml.writeStartElement(u"xdr:xfrm"_s);
    xml.writeEmptyElement(u"a:off"_s);
    xml.writeAttribute(u"x"_s, u"0");
    xml.writeAttribute(u"y"_s, u"0");
    extent(xml, u"a:ext"_s, {0, 0});
    xml.writeEndElement();
    xml.writeStartElement(u"a:graphic"_s);
    xml.writeStartElement(u"a:graphicData"_s);
    xml.writeAttribute(u"uri"_s, ChartNs);
    xml.writeEmptyElement(u"c:chart"_s);
    xml.writeAttribute(u"r:id"_s, u"rId"_s + id);
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEmptyElement(u"xdr:clientData"_s);
    xml.writeEndElement();
}

}

bool readDrawings(const QByteArray &drawing, const std::function<QByteArray(QString)> &media,
                  const std::function<QByteArray(QString)> &charts, Sheet &sheet, qint64 &remainingPixels)
{
    QDomDocument xml;
    if (!xml.setContent(drawing, QDomDocument::ParseOption::UseNamespaceProcessing))
        return false;
    const auto root = xml.documentElement();
    if (root.localName() != u"wsDr")
        return false;
    bool supported = true;
    for (auto anchor = root.firstChildElement(); !anchor.isNull(); anchor = anchor.nextSiblingElement()) {
        const auto from = child(anchor, u"from");
        const auto cell = anchorCell(from);
        const auto offset = anchorOffset(from);
        const auto size = drawingSize(sheet, anchor, cell, offset);
        if (!cell.isValid() || size.isEmpty() || offset.x() < 0 || offset.y() < 0) {
            supported = false;
            continue;
        }
        const auto frame = child(anchor, u"graphicFrame");
        if (!frame.isNull()) {
            const auto chartRef = child(child(child(frame, u"graphic"), u"graphicData"), u"chart");
            const auto id = chartRef.attributeNS(QString(OfficeRelsNs), u"id"_s);
            SheetChart chart;
            chart.anchor = cell;
            chart.offset = offset;
            chart.size = size;
            bool advanced = false;
            if (id.isEmpty() || !readChart(charts(id), chart, advanced)) {
                supported = false;
            } else {
                sheet.charts.append(std::move(chart));
                supported &= !advanced;
            }
            continue;
        }
        const auto picture = child(anchor, u"pic");
        const auto fill = child(picture, u"blipFill");
        const auto blip = child(fill, u"blip");
        const bool fixedSize = anchor.localName() == u"oneCellAnchor"
            || (anchor.localName() == u"twoCellAnchor" && anchor.attribute(u"editAs"_s) == u"oneCell");
        if (!fixedSize || picture.isNull() || !plainPicture(picture, fill)) {
            supported = false;
            continue;
        }
        auto bytes = media(blip.attributeNS(QString(OfficeRelsNs), u"embed"_s));
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        const auto imageSize = reader.size();
        const qint64 pixelCount = qint64(imageSize.width()) * imageSize.height();
        if (imageSize.isEmpty() || pixelCount > MaxPicturePixels || pixelCount > remainingPixels) {
            supported = false;
            continue;
        }
        auto image = reader.read();
        if (image.isNull()) {
            supported = false;
            continue;
        }
        remainingPixels -= pixelCount;
        const auto name = child(child(picture, u"nvPicPr"), u"cNvPr").attribute(u"name"_s);
        sheet.pictures.append({cell, offset, size, name, std::move(image)});
    }
    return supported;
}

QByteArray writeDrawings(const Sheet &sheet)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"xdr:wsDr"_s);
    xml.writeNamespace(DrawingNs, u"xdr");
    xml.writeNamespace(ArtNs, u"a");
    xml.writeNamespace(OfficeRelsNs, u"r");
    if (!sheet.charts.isEmpty())
        xml.writeNamespace(ChartNs, u"c");
    const auto &pictures = sheet.pictures;
    for (qsizetype index = 0; index < pictures.size(); ++index) {
        const auto &picture = pictures.at(index);
        const auto id = QString::number(index + 1);
        startAnchor(xml, picture.anchor, picture.offset, picture.size);
        xml.writeStartElement(u"xdr:pic"_s);
        xml.writeStartElement(u"xdr:nvPicPr"_s);
        xml.writeEmptyElement(u"xdr:cNvPr"_s);
        xml.writeAttribute(u"id"_s, id);
        xml.writeAttribute(u"name"_s, picture.name.isEmpty() ? uiText(u"图片 %1").arg(id) : picture.name);
        xml.writeStartElement(u"xdr:cNvPicPr"_s);
        xml.writeEmptyElement(u"a:picLocks"_s);
        xml.writeAttribute(u"noChangeAspect"_s, u"1");
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeStartElement(u"xdr:blipFill"_s);
        xml.writeEmptyElement(u"a:blip"_s);
        xml.writeAttribute(u"r:embed"_s, u"rId"_s + id);
        xml.writeStartElement(u"a:stretch"_s);
        xml.writeEmptyElement(u"a:fillRect"_s);
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeStartElement(u"xdr:spPr"_s);
        xml.writeStartElement(u"a:prstGeom"_s);
        xml.writeAttribute(u"prst"_s, u"rect");
        xml.writeEmptyElement(u"a:avLst"_s);
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeEmptyElement(u"xdr:clientData"_s);
        xml.writeEndElement();
    }
    for (int index = 0; index < sheet.charts.size(); ++index)
        writeChartAnchor(xml, sheet.charts.at(index), QString::number(pictures.size() + index + 1));
    xml.writeEndDocument();
    return bytes;
}

}
