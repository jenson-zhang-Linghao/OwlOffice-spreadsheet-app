#pragma once

#include "model/Workbook.h"

class QXmlStreamReader;
class QXmlStreamWriter;

namespace hump::xlsx {

inline constexpr auto ThreadNamespace = u"http://schemas.microsoft.com/office/spreadsheetml/2018/threadedcomments";
inline constexpr auto ThreadRelationship = u"http://schemas.microsoft.com/office/2017/10/relationships/threadedComment";
inline constexpr auto PersonRelationship = u"http://schemas.microsoft.com/office/2017/10/relationships/person";

bool readValidations(QXmlStreamReader &xml, QList<DataValidation> &rules);
void writeValidations(QXmlStreamWriter &xml, const QList<DataValidation> &rules);
bool readFilter(QXmlStreamReader &xml, AutoFilter &filter);
void writeFilter(QXmlStreamWriter &xml, const AutoFilter &filter);
bool readConditionalFormats(QXmlStreamReader &xml, const QList<CellStyle> &differential,
                            QList<std::pair<int, ConditionalFormat>> &rules);
void writeConditionalFormats(QXmlStreamWriter &xml, const Sheet &sheet, int originalDifferentialCount, int &differentialIndex);
bool readNotes(const QByteArray &bytes, Sheet &sheet);
bool hasNotes(const Sheet &sheet);
QByteArray writeNotes(const Sheet &sheet);
QByteArray writeNoteDrawing(const Sheet &sheet);
bool isNoteDrawing(const QByteArray &bytes);
bool hasThreads(const Sheet &sheet);
bool readThreads(const QByteArray &bytes, Sheet &sheet);
QByteArray writeThreads(const Sheet &sheet);
QByteArray writePeople(const Workbook &book);
bool readTable(const QByteArray &bytes, StyledTable &table, AutoFilter &filter);
QByteArray writeTable(const Sheet &sheet, const StyledTable &table, int id);

}
