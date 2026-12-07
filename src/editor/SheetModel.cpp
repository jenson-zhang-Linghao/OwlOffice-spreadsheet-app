#include "editor/SheetModel.h"
#include "model/CellInput.h"
#include "model/NumberFormat.h"

#include <QFont>

namespace hump {

SheetModel::SheetModel(const Workbook &book, const FormulaResults &results, QObject *parent)
    : QAbstractTableModel(parent), m_book(book), m_results(results)
{
}

int SheetModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : MaxRows;
}

int SheetModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : MaxColumns;
}

const CellStyle &SheetModel::cellStyle(Address address) const
{
    return m_book.style(m_book.sheets.at(m_book.active).cell(address).style);
}

CellStyle SheetModel::displayStyle(Address address) const
{
    auto style = cellStyle(address);
    for (const auto &table : m_book.sheets.at(m_book.active).tables) {
        if (!table.range.contains(address))
            continue;
        const auto [header, stripe] = tableColors(table.theme);
        const int row = address.row - table.range.first.row;
        if (table.header && row == 0) {
            if (!style.background.isValid()) style.background = header;
            if (!style.foreground.isValid()) style.foreground = Qt::white;
            if (!style.explicitBold)
                style.bold = true;
        } else if (table.striped && (row - int(table.header)) % 2 == 0 && !style.background.isValid()) {
            style.background = stripe;
        }
        break;
    }
    const auto override = m_conditionalStyles.constFind(address.key());
    if (override != m_conditionalStyles.cend()) {
        if (override->fill.isValid()) style.background = override->fill;
        if (override->foreground.isValid()) style.foreground = override->foreground;
    }
    return style;
}

bool SheetModel::hasNote(Address address) const
{
    const auto cell = m_book.sheets.at(m_book.active).cell(address);
    return !cell.note.isEmpty() || !cell.comments.isEmpty();
}

QVariant SheetModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const Address address{index.row(), index.column()};
    const auto &sheet = m_book.sheets.at(m_book.active);
    const auto cell = sheet.cell(address);
    if (role == Qt::EditRole)
        return cellInputText(m_book, cell);
    const auto &style = m_book.style(cell.style);
    if (role == Qt::FontRole) {
        QFont font(style.family.isEmpty() ? QStringLiteral("Arial") : style.family);
        font.setPointSizeF(qMax(3.0, style.pointSize * sheet.zoom / 100.0));
        font.setBold(style.bold);
        font.setItalic(style.italic);
        font.setUnderline(style.underline);
        font.setStrikeOut(style.strike);
        return font;
    }
    if (role == Qt::ForegroundRole && style.foreground.isValid())
        return style.foreground;
    if (role == Qt::BackgroundRole && style.background.isValid())
        return style.background;
    if (role != Qt::DisplayRole && role != Qt::TextAlignmentRole && role != Qt::ToolTipRole)
        return {};
    const auto value = calculatedValue(cell, m_results, m_book.active, address);
    if (role == Qt::TextAlignmentRole) {
        const bool formulaAsText = sheet.showFormulas && !cell.formula.isEmpty();
        const auto defaultAlignment = value.type == Value::Number && !formulaAsText ? Qt::AlignRight
            : (value.type == Value::Boolean || value.type == Value::Error) && !formulaAsText ? Qt::AlignHCenter
            : Qt::AlignLeft;
        return int((style.horizontal ? style.horizontal : defaultAlignment) | style.vertical);
    }
    if (role == Qt::ToolTipRole) {
        if (!cell.comments.isEmpty()) {
            QStringList messages;
            for (const auto &entry : cell.comments)
                messages.append(entry.text);
            return messages.join(QStringLiteral("\n\n"));
        }
        if (!cell.note.isEmpty())
            return cell.noteAuthor.isEmpty() ? cell.note : cell.noteAuthor + QStringLiteral("\n") + cell.note;
        return cell.formula.isEmpty() ? QVariant{} : QVariant(cellInputText(m_book, cell));
    }
    return sheet.showFormulas && !cell.formula.isEmpty() ? cellInputText(m_book, cell) : displayValue(value, style, m_book.date1904);
}

QVariant SheetModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole)
        return {};
    return orientation == Qt::Horizontal ? columnName(section) : QString::number(section + 1);
}

Qt::ItemFlags SheetModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::NoItemFlags;
    auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (!m_book.protectedDocument)
        flags |= Qt::ItemIsEditable;
    return flags;
}

bool SheetModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != Qt::EditRole || !index.isValid() || m_book.protectedDocument)
        return false;
    emit textEdited({index.row(), index.column()}, value.toString());
    return true;
}

void SheetModel::refresh()
{
    m_conditionalStyles = conditionalStyles(m_book.sheets.at(m_book.active), m_results, m_book.active);
    m_chartData.clear();
    for (const auto &chart : sheet().charts)
        m_chartData.append(resolveChartData(m_book, m_results, m_book.active, chart));
    emit dataChanged(index(0, 0), index(MaxRows - 1, MaxColumns - 1));
}

const ChartData &SheetModel::chartData(int index) const
{
    static const ChartData empty;
    return index >= 0 && index < m_chartData.size() ? m_chartData.at(index) : empty;
}

}
