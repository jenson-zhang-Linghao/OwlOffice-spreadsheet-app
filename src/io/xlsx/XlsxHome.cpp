#include "io/xlsx/XlsxHome.h"
#include "ui/UiLanguage.h"
#include "io/xlsx/XlsxStyles.h"

#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

using namespace Qt::StringLiterals;

namespace hump::xlsx {
namespace {

using Kind = ConditionalFormat::Kind;
constexpr auto RevisionNs = u"http://schemas.microsoft.com/office/spreadsheetml/2014/revision";
constexpr auto CompatibilityNs = u"http://schemas.openxmlformats.org/markup-compatibility/2006";
const QMap<QString, Kind> Operators{{u"greaterThan"_s, Kind::Greater}, {u"lessThan"_s, Kind::Less},
                                   {u"between"_s, Kind::Between}, {u"equal"_s, Kind::Equal}};

bool flag(QStringView value)
{
    return value == u"1" || value == u"true";
}

QString ooxmlColor(const QColor &color)
{
    return u"FF"_s + color.name().sliced(1).toUpper();
}

void writeStop(QXmlStreamWriter &xml, const QString &name, const QString &value = {})
{
    xml.writeEmptyElement(u"cfvo"_s);
    xml.writeAttribute(u"type"_s, name);
    if (!value.isEmpty())
        xml.writeAttribute(u"val"_s, value);
}

bool colorScale(QXmlStreamReader &xml, ConditionalFormat &rule)
{
    QStringList stops;
    QList<QColor> colors;
    while (xml.readNextStartElement()) {
        const auto attrs = xml.attributes();
        if (xml.name() == u"cfvo") {
            const auto type = attrs.value(u"type").toString();
            stops.append(type == u"percentile" ? type + attrs.value(u"val").toString() : type);
        } else if (xml.name() == u"color") {
            colors.append(QColor(u'#' + attrs.value(u"rgb").right(6).toString()));
        }
        xml.skipCurrentElement();
    }
    if (stops.size() != colors.size() || (stops.size() != 2 && stops.size() != 3)
        || stops.first() != u"min" || stops.last() != u"max" || (stops.size() == 3 && stops.at(1) != u"percentile50"))
        return false;
    for (const auto &color : colors) {
        if (!color.isValid())
            return false;
    }
    rule.low = colors.first();
    rule.high = colors.last();
    rule.middle = stops.size() == 3 ? colors.at(1) : QColor{};
    return true;
}

bool readRule(QXmlStreamReader &xml, const QList<CellStyle> &differential, ConditionalFormat &rule)
{
    const auto attrs = xml.attributes();
    const auto type = attrs.value(u"type").toString();
    bool valid = true;
    if (type == u"cellIs") {
        const auto it = Operators.constFind(attrs.value(u"operator").toString());
        valid = it != Operators.cend();
        if (valid)
            rule.kind = it.value();
    } else if (type == u"containsText") {
        rule.kind = Kind::Text;
        rule.text = attrs.value(u"text").toString();
        valid = !rule.text.isEmpty();
    } else if (type == u"duplicateValues") {
        rule.kind = Kind::Duplicate;
    } else if (type == u"colorScale") {
        rule.kind = Kind::ColorScale;
    } else {
        valid = false;
    }
    if (rule.kind != Kind::ColorScale) {
        bool ok = false;
        const auto index = attrs.value(u"dxfId").toInt(&ok);
        if (ok && index >= 0 && index < differential.size()) {
            rule.originalDifferentialId = index;
            rule.fill = differential.at(index).background;
            rule.foreground = differential.at(index).foreground;
        } else {
            valid = false;
        }
    }
    QList<QString> operands;
    bool foundColors = false;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"formula")
            operands.append(xml.readElementText());
        else if (xml.name() == u"colorScale" && rule.kind == Kind::ColorScale)
            foundColors = colorScale(xml, rule);
        else
            xml.skipCurrentElement();
    }
    if (type == u"cellIs") {
        bool first = false;
        bool second = false;
        rule.first = operands.value(0).toDouble(&first);
        rule.second = operands.value(1).toDouble(&second);
        valid &= first && (rule.kind != Kind::Between || second);
    }
    return valid && (type != u"colorScale" || foundColors);
}

QString noteText(QXmlStreamReader &xml)
{
    QString result;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"t")
            result += xml.readElementText();
        else if (xml.name() == u"r")
            result += noteText(xml);
        else
            xml.skipCurrentElement();
    }
    return result;
}

QString decodeAnnotation(const QString &text)
{
    static const QRegularExpression escape(u"_x([0-9a-f]{4})_"_s, QRegularExpression::CaseInsensitiveOption);
    QString result;
    qsizetype from = 0;
    auto matches = escape.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(text).sliced(from, match.capturedStart() - from);
        result += QChar(ushort(match.capturedView(1).toUInt(nullptr, 16)));
        from = match.capturedEnd();
    }
    return result + QStringView(text).sliced(from);
}

QString encodeAnnotation(const QString &text)
{
    static const QRegularExpression escape(u"_x[0-9a-f]{4}_"_s, QRegularExpression::CaseInsensitiveOption);
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto ch = text.at(i);
        if (ch == u'_' && escape.match(text, i, QRegularExpression::NormalMatch,
                                       QRegularExpression::AnchorAtOffsetMatchOption).hasMatch()) {
            result += u"_x005F_"_s;
        } else if ((ch.unicode() < 32 && ch != u'\t' && ch != u'\n') || ch.unicode() >= 0xfffe) {
            result += u"_x%1_"_s.arg(uint(ch.unicode()), 4, 16, QLatin1Char('0'));
        } else {
            result += ch;
        }
    }
    return result;
}

QString threadRoot(const Cell &cell)
{
    for (const auto &message : cell.comments) {
        if (message.parent.isEmpty())
            return message.id;
    }
    return {};
}

bool hasAnnotation(const Cell &cell)
{
    return !cell.note.isEmpty() || !cell.comments.isEmpty();
}

QString annotationAuthor(const Cell &cell)
{
    const auto id = threadRoot(cell);
    return id.isEmpty() ? cell.noteAuthor : u"tc="_s + id;
}

QString annotationText(const Cell &cell)
{
    if (cell.comments.isEmpty() || (cell.noteAuthor.startsWith(u"tc=") && !cell.note.isEmpty()))
        return cell.note;
    QStringList messages;
    for (const auto &message : cell.comments)
        messages.append(message.text);
    return messages.join(u"\n\n"_s);
}

}

bool readFilter(QXmlStreamReader &xml, AutoFilter &filter)
{
    filter.range = Range::parse(xml.attributes().value(u"ref"));
    bool supported = filter.range.isValid();
    while (xml.readNextStartElement()) {
        if (xml.name() != u"filterColumn") {
            supported = false;
            xml.skipCurrentElement();
            continue;
        }
        bool valid = false;
        const auto relative = xml.attributes().value(u"colId").toInt(&valid);
        const int width = filter.range.last.column - filter.range.first.column;
        if (!valid || relative < 0 || relative > width) {
            supported = false;
            xml.skipCurrentElement();
            continue;
        }
        QSet<QString> values;
        while (xml.readNextStartElement()) {
            if (xml.name() != u"filters") {
                supported = false;
                xml.skipCurrentElement();
                continue;
            }
            if (flag(xml.attributes().value(u"blank")))
                values.insert(QString{});
            while (xml.readNextStartElement()) {
                if (xml.name() == u"filter")
                    values.insert(xml.attributes().value(u"val").toString());
                else
                    supported = false;
                xml.skipCurrentElement();
            }
        }
        if (!values.isEmpty())
            filter.values.insert(filter.range.first.column + relative, std::move(values));
    }
    return supported;
}

void writeFilter(QXmlStreamWriter &xml, const AutoFilter &filter)
{
    if (!filter.range.isValid())
        return;
    xml.writeStartElement(u"autoFilter"_s);
    xml.writeAttribute(u"ref"_s, filter.range.name());
    for (auto it = filter.values.cbegin(); it != filter.values.cend(); ++it) {
        xml.writeStartElement(u"filterColumn"_s);
        xml.writeAttribute(u"colId"_s, QString::number(it.key() - filter.range.first.column));
        xml.writeStartElement(u"filters"_s);
        if (it.value().contains(QString{}))
            xml.writeAttribute(u"blank"_s, u"1");
        auto values = it.value().values();
        values.sort();
        for (const auto &value : values) {
            if (value.isEmpty())
                continue;
            xml.writeEmptyElement(u"filter"_s);
            xml.writeAttribute(u"val"_s, value);
        }
        xml.writeEndElement();
        xml.writeEndElement();
    }
    xml.writeEndElement();
}

bool readConditionalFormats(QXmlStreamReader &xml, const QList<CellStyle> &differential,
                            QList<std::pair<int, ConditionalFormat>> &rules)
{
    const auto areas = xml.attributes().value(u"sqref").toString().simplified().split(u' ', Qt::SkipEmptyParts);
    bool supported = !areas.isEmpty();
    while (xml.readNextStartElement()) {
        if (xml.name() != u"cfRule") {
            supported = false;
            xml.skipCurrentElement();
            continue;
        }
        const int priority = xml.attributes().value(u"priority").toInt();
        ConditionalFormat rule;
        if (!readRule(xml, differential, rule)) {
            supported = false;
            continue;
        }
        for (const auto &area : areas) {
            rule.range = Range::parse(area);
            if (rule.range.isValid())
                rules.append({priority, rule});
            else
                supported = false;
        }
    }
    return supported;
}

void writeConditionalFormats(QXmlStreamWriter &xml, const Sheet &sheet, int originalDifferentialCount, int &differentialIndex)
{
    int priority = 0;
    for (const auto &rule : sheet.conditionalFormats) {
        xml.writeStartElement(u"conditionalFormatting"_s);
        xml.writeAttribute(u"sqref"_s, rule.range.name());
        xml.writeStartElement(u"cfRule"_s);
        xml.writeAttribute(u"priority"_s, QString::number(++priority));
        if (rule.kind != Kind::ColorScale) {
            const int id = rule.usesOriginalDifferential(originalDifferentialCount) ? rule.originalDifferentialId : differentialIndex++;
            xml.writeAttribute(u"dxfId"_s, QString::number(id));
        }
        if (rule.kind == Kind::ColorScale) {
            xml.writeAttribute(u"type"_s, u"colorScale");
            xml.writeStartElement(u"colorScale"_s);
            writeStop(xml, u"min"_s);
            if (rule.middle.isValid())
                writeStop(xml, u"percentile"_s, u"50"_s);
            writeStop(xml, u"max"_s);
            for (const auto &color : {rule.low, rule.middle, rule.high}) {
                if (color.isValid()) {
                    xml.writeEmptyElement(u"color"_s);
                    xml.writeAttribute(u"rgb"_s, ooxmlColor(color));
                }
            }
            xml.writeEndElement();
        } else if (rule.kind == Kind::Duplicate) {
            xml.writeAttribute(u"type"_s, u"duplicateValues");
        } else if (rule.kind == Kind::Text) {
            xml.writeAttribute(u"type"_s, u"containsText");
            xml.writeAttribute(u"operator"_s, u"containsText");
            xml.writeAttribute(u"text"_s, rule.text);
            auto literal = rule.text;
            literal.replace(u'"', u"\"\""_s);
            xml.writeTextElement(u"formula"_s, u"NOT(ISERROR(SEARCH(\"%1\",%2)))"_s.arg(literal, rule.range.first.name()));
        } else {
            xml.writeAttribute(u"type"_s, u"cellIs");
            xml.writeAttribute(u"operator"_s, Operators.key(rule.kind));
            xml.writeTextElement(u"formula"_s, QString::number(rule.first, 'g', 17));
            if (rule.kind == Kind::Between)
                xml.writeTextElement(u"formula"_s, QString::number(rule.second, 'g', 17));
        }
        xml.writeEndElement();
        xml.writeEndElement();
    }
}

bool hasNotes(const Sheet &sheet)
{
    for (const auto &cell : sheet.cells()) {
        if (hasAnnotation(cell))
            return true;
    }
    return false;
}

bool readNotes(const QByteArray &bytes, Sheet &sheet)
{
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"comments")
        return false;
    QStringList authors;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"authors") {
            while (xml.readNextStartElement())
                authors.append(decodeAnnotation(xml.readElementText()));
        } else if (xml.name() == u"commentList") {
            while (xml.readNextStartElement()) {
                const auto attrs = xml.attributes();
                const auto address = Address::parse(attrs.value(u"ref"));
                auto cell = sheet.cell(address);
                cell.noteAuthor = authors.value(attrs.value(u"authorId").toInt());
                while (xml.readNextStartElement()) {
                    if (xml.name() == u"text")
                        cell.note = decodeAnnotation(noteText(xml));
                    else
                        xml.skipCurrentElement();
                }
                sheet.setCell(address, std::move(cell));
            }
        } else {
            xml.skipCurrentElement();
        }
    }
    return !xml.hasError();
}

QByteArray writeNotes(const Sheet &sheet)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"comments"_s);
    xml.writeDefaultNamespace(SpreadsheetNs);
    if (hasThreads(sheet)) {
        xml.writeNamespace(RevisionNs, u"xr");
        xml.writeNamespace(CompatibilityNs, u"mc");
        xml.writeAttribute(CompatibilityNs, u"Ignorable"_s, u"xr");
    }
    QStringList authors;
    for (const auto &cell : sheet.cells()) {
        if (hasAnnotation(cell)) {
            const auto author = annotationAuthor(cell);
            if (!authors.contains(author))
                authors.append(author);
        }
    }
    xml.writeStartElement(u"authors"_s);
    for (const auto &name : authors)
        xml.writeTextElement(u"author"_s, encodeAnnotation(name));
    xml.writeEndElement();
    xml.writeStartElement(u"commentList"_s);
    for (auto it = sheet.cells().cbegin(); it != sheet.cells().cend(); ++it) {
        if (!hasAnnotation(it.value()))
            continue;
        xml.writeStartElement(u"comment"_s);
        xml.writeAttribute(u"ref"_s, Address::fromKey(it.key()).name());
        xml.writeAttribute(u"authorId"_s, QString::number(authors.indexOf(annotationAuthor(it.value()))));
        const auto root = threadRoot(it.value());
        if (!root.isEmpty())
            xml.writeAttribute(RevisionNs, u"uid"_s, root);
        xml.writeStartElement(u"text"_s);
        xml.writeStartElement(u"t"_s);
        xml.writeAttribute(u"xml:space"_s, u"preserve");
        xml.writeCharacters(encodeAnnotation(annotationText(it.value())));
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return bytes;
}

bool isNoteDrawing(const QByteArray &bytes)
{
    QXmlStreamReader xml(bytes);
    bool note = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == u"ClientData") {
            if (xml.attributes().value(u"ObjectType") != u"Note")
                return false;
            note = true;
        }
    }
    return note && !xml.hasError();
}

QByteArray writeNoteDrawing(const Sheet &sheet)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"xml"_s);
    xml.writeNamespace(u"urn:schemas-microsoft-com:vml", u"v");
    xml.writeNamespace(u"urn:schemas-microsoft-com:office:office", u"o");
    xml.writeNamespace(u"urn:schemas-microsoft-com:office:excel", u"x");
    xml.writeStartElement(u"v:shapetype"_s);
    xml.writeAttribute(u"id"_s, u"_x0000_t202");
    xml.writeAttribute(u"coordsize"_s, u"21600,21600");
    xml.writeAttribute(u"o:spt"_s, u"202");
    xml.writeAttribute(u"path"_s, u"m,l,21600r21600,l21600,xe");
    xml.writeEmptyElement(u"v:stroke"_s);
    xml.writeAttribute(u"joinstyle"_s, u"miter");
    xml.writeEndElement();
    int id = 1024;
    for (auto it = sheet.cells().cbegin(); it != sheet.cells().cend(); ++it) {
        if (!hasAnnotation(it.value()))
            continue;
        const auto address = Address::fromKey(it.key());
        xml.writeStartElement(u"v:shape"_s);
        xml.writeAttribute(u"id"_s, u"_x0000_s%1"_s.arg(++id));
        xml.writeAttribute(u"type"_s, u"#_x0000_t202");
        xml.writeAttribute(u"style"_s, u"position:absolute;width:144pt;height:80pt;visibility:hidden");
        xml.writeAttribute(u"fillcolor"_s, u"#ffffe1");
        xml.writeStartElement(u"v:textbox"_s);
        xml.writeEmptyElement(u"div"_s);
        xml.writeEndElement();
        xml.writeStartElement(u"x:ClientData"_s);
        xml.writeAttribute(u"ObjectType"_s, u"Note");
        xml.writeEmptyElement(u"x:MoveWithCells"_s);
        xml.writeEmptyElement(u"x:SizeWithCells"_s);
        const auto right = qMin(address.column + 3, MaxColumns - 1);
        const auto bottom = qMin(address.row + 4, MaxRows - 1);
        xml.writeTextElement(u"x:Anchor"_s, u"%1, 16, %2, 2, %3, 16, %4, 8"_s
            .arg(address.column).arg(address.row).arg(right).arg(bottom));
        xml.writeTextElement(u"x:Row"_s, QString::number(address.row));
        xml.writeTextElement(u"x:Column"_s, QString::number(address.column));
        xml.writeEndElement();
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return bytes;
}



bool hasThreads(const Sheet &sheet)
{
    for (const auto &cell : sheet.cells()) {
        if (!cell.comments.isEmpty())
            return true;
    }
    return false;
}

bool readThreads(const QByteArray &bytes, Sheet &sheet)
{
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"ThreadedComments" || xml.namespaceUri() != ThreadNamespace)
        return false;
    bool supported = true;
    while (xml.readNextStartElement()) {
        if (xml.name() != u"threadedComment") {
            supported = false;
            xml.skipCurrentElement();
            continue;
        }
        const auto attrs = xml.attributes();
        const auto address = Address::parse(attrs.value(u"ref"));
        ThreadedComment message{.id = attrs.value(u"id").toString(), .person = attrs.value(u"personId").toString(),
            .parent = attrs.value(u"parentId").toString(), .date = attrs.value(u"dT").toString(),
            .resolved = flag(attrs.value(u"done"))};
        while (xml.readNextStartElement()) {
            if (xml.name() == u"text") {
                message.text = decodeAnnotation(xml.readElementText());
            } else if (xml.name() == u"mentions") {
                while (xml.readNextStartElement()) {
                    const auto mention = xml.attributes();
                    message.mentions.append({mention.value(u"mentionId").toString(), mention.value(u"mentionpersonId").toString(),
                        mention.value(u"startIndex").toInt(), mention.value(u"length").toInt()});
                    xml.skipCurrentElement();
                }
            } else {
                supported = false;
                xml.skipCurrentElement();
            }
        }
        if (!address.isValid() || message.id.isEmpty() || message.person.isEmpty()) {
            supported = false;
            continue;
        }
        auto cell = sheet.cell(address);
        cell.comments.append(std::move(message));
        sheet.setCell(address, std::move(cell));
    }
    return supported && !xml.hasError();
}

QByteArray writeThreads(const Sheet &sheet)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"ThreadedComments"_s);
    xml.writeDefaultNamespace(ThreadNamespace);
    for (auto cell = sheet.cells().cbegin(); cell != sheet.cells().cend(); ++cell) {
        const auto ref = Address::fromKey(cell.key()).name();
        for (const auto &message : cell->comments) {
            xml.writeStartElement(u"threadedComment"_s);
            xml.writeAttribute(u"ref"_s, ref);
            xml.writeAttribute(u"id"_s, message.id);
            xml.writeAttribute(u"personId"_s, message.person);
            if (!message.parent.isEmpty()) xml.writeAttribute(u"parentId"_s, message.parent);
            if (!message.date.isEmpty()) xml.writeAttribute(u"dT"_s, message.date);
            if (message.resolved) xml.writeAttribute(u"done"_s, u"1");
            xml.writeTextElement(u"text"_s, encodeAnnotation(message.text));
            if (!message.mentions.isEmpty()) {
                xml.writeStartElement(u"mentions"_s);
                for (const auto &mention : message.mentions) {
                    xml.writeEmptyElement(u"mention"_s);
                    xml.writeAttribute(u"mentionId"_s, mention.id);
                    xml.writeAttribute(u"mentionpersonId"_s, mention.person);
                    xml.writeAttribute(u"startIndex"_s, QString::number(mention.start));
                    xml.writeAttribute(u"length"_s, QString::number(mention.length));
                }
                xml.writeEndElement();
            }
            xml.writeEndElement();
        }
    }
    xml.writeEndDocument();
    return bytes;
}

QByteArray writePeople(const Workbook &book)
{
    if (!book.commentPeople.isEmpty())
        return book.commentPeople;
    QSet<QString> identities;
    for (const auto &sheet : book.sheets) {
        for (const auto &cell : sheet.cells()) {
            for (const auto &comment : cell.comments) {
                identities.insert(comment.person);
                for (const auto &mention : comment.mentions)
                    identities.insert(mention.person);
            }
        }
    }
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"personList"_s);
    xml.writeDefaultNamespace(ThreadNamespace);
    auto ordered = identities.values();
    ordered.sort();
    for (const auto &identity : ordered) {
        xml.writeEmptyElement(u"person"_s);
        xml.writeAttribute(u"id"_s, identity);
        xml.writeAttribute(u"displayName"_s, uiTextView(u"未知作者"));
    }
    xml.writeEndDocument();
    return bytes;
}

bool readTable(const QByteArray &bytes, StyledTable &table, AutoFilter &filter)
{
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"table")
        return false;
    const auto attributes = xml.attributes();
    table.name = attributes.value(u"displayName").toString();
    if (table.name.isEmpty())
        table.name = attributes.value(u"name").toString();
    table.range = Range::parse(attributes.value(u"ref"));
    table.header = attributes.value(u"headerRowCount") != u"0";
    bool supported = table.range.isValid() && !table.name.isEmpty() && attributes.value(u"totalsRowCount").toInt() == 0;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"autoFilter") {
            supported &= readFilter(xml, filter);
        } else if (xml.name() == u"tableStyleInfo") {
            const auto style = xml.attributes();
            table.theme = style.value(u"name").toString();
            table.striped = flag(style.value(u"showRowStripes"));
            if (flag(style.value(u"showColumnStripes")) || flag(style.value(u"showFirstColumn"))
                || flag(style.value(u"showLastColumn")))
                supported = false;
            if (table.theme != u"TableStyleMedium2" && table.theme != u"TableStyleMedium4" && table.theme != u"TableStyleMedium5")
                supported = false;
            xml.skipCurrentElement();
        } else if (xml.name() == u"tableColumns") {
            while (xml.readNextStartElement()) {
                const auto column = xml.attributes();
                if (column.hasAttribute(u"totalsRowFunction") || column.hasAttribute(u"totalsRowLabel")
                    || column.hasAttribute(u"dataDxfId"))
                    supported = false;
                while (xml.readNextStartElement()) {
                    supported = false;
                    xml.skipCurrentElement();
                }
            }
        } else {
            supported = false;
            xml.skipCurrentElement();
        }
    }
    return supported && !xml.hasError();
}

QByteArray writeTable(const Sheet &sheet, const StyledTable &table, int id)
{
    QByteArray bytes;
    QXmlStreamWriter xml(&bytes);
    xml.writeStartDocument();
    xml.writeStartElement(u"table"_s);
    xml.writeDefaultNamespace(SpreadsheetNs);
    xml.writeAttribute(u"id"_s, QString::number(id));
    xml.writeAttribute(u"name"_s, table.name);
    xml.writeAttribute(u"displayName"_s, table.name);
    xml.writeAttribute(u"ref"_s, table.range.name());
    xml.writeAttribute(u"headerRowCount"_s, table.header ? u"1" : u"0");
    xml.writeAttribute(u"totalsRowShown"_s, u"0");
    if (table.header && sheet.filter.range == table.range)
        writeFilter(xml, sheet.filter);
    xml.writeStartElement(u"tableColumns"_s);
    const int count = table.range.last.column - table.range.first.column + 1;
    xml.writeAttribute(u"count"_s, QString::number(count));
    QSet<QString> names;
    for (int i = 0; i < count; ++i) {
        const auto address = Address{table.range.first.row, table.range.first.column + i};
        auto name = table.header ? sheet.cell(address).entry().trimmed().left(255) : QString{};
        if (name.isEmpty())
            name = u"Column%1"_s.arg(i + 1);
        const auto base = name;
        for (int suffix = 2; names.contains(name.toCaseFolded()); ++suffix)
            name = base.left(245) + u"_%1"_s.arg(suffix);
        names.insert(name.toCaseFolded());
        xml.writeEmptyElement(u"tableColumn"_s);
        xml.writeAttribute(u"id"_s, QString::number(i + 1));
        xml.writeAttribute(u"name"_s, name);
    }
    xml.writeEndElement();
    xml.writeEmptyElement(u"tableStyleInfo"_s);
    xml.writeAttribute(u"name"_s, table.theme);
    xml.writeAttribute(u"showFirstColumn"_s, u"0");
    xml.writeAttribute(u"showLastColumn"_s, u"0");
    xml.writeAttribute(u"showRowStripes"_s, table.striped ? u"1" : u"0");
    xml.writeAttribute(u"showColumnStripes"_s, u"0");
    xml.writeEndDocument();
    return bytes;
}

}
