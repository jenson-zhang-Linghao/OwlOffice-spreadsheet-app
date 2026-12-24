#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetView.h"
#include "editor/SheetModel.h"
#include "formula/References.h"
#include "model/HomeFormats.h"
#include "model/NumberFormat.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr qint64 AreaLimit = 200'000;

class FilterValuesModel final : public QAbstractListModel
{
public:
    FilterValuesModel(QStringList values, QSet<QString> checked, QObject *parent)
        : QAbstractListModel(parent), m_values(std::move(values)), m_checked(std::move(checked)) {}

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : int(m_values.size());
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid())
            return {};
        const auto &key = m_values.at(index.row());
        if (role == Qt::DisplayRole)
            return key.isEmpty() ? uiText(u"（空白）") : key;
        if (role == Qt::CheckStateRole)
            return m_checked.contains(key) ? Qt::Checked : Qt::Unchecked;
        return {};
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        return index.isValid() ? QAbstractListModel::flags(index) | Qt::ItemIsUserCheckable : Qt::NoItemFlags;
    }

    bool setData(const QModelIndex &index, const QVariant &value, int role) override
    {
        if (role != Qt::CheckStateRole || !index.isValid())
            return false;
        setChecked(index, value.toInt() == Qt::Checked);
        emit dataChanged(index, index, {Qt::CheckStateRole});
        return true;
    }

    void checkMatches(const QSortFilterProxyModel &matches, bool checked)
    {
        for (int row = 0; row < matches.rowCount(); ++row)
            setChecked(matches.mapToSource(matches.index(row, 0)), checked);
        if (!m_values.isEmpty())
            emit dataChanged(index(0), index(rowCount() - 1), {Qt::CheckStateRole});
    }

    const QSet<QString> &checked() const { return m_checked; }

private:
    void setChecked(const QModelIndex &index, bool checked)
    {
        const auto &key = m_values.at(index.row());
        if (checked)
            m_checked.insert(key);
        else
            m_checked.remove(key);
    }

    QStringList m_values;
    QSet<QString> m_checked;
};

Cell transferred(Cell cell, Address from, Address to)
{
    if (!cell.formula.isEmpty()) {
        cell.formula = shiftFormula(cell.formula, to.row - from.row, to.column - from.column);
        cell.savedResult = {};
    }
    return cell;
}

const QRegularExpression SeriesSuffix(u"([0-9]{1,12})$"_s);

Cell seriesCell(Cell first, const Cell &second, int step)
{
    if (first.value.type == Value::Number && first.formula.isEmpty()) {
        const double interval = second.formula.isEmpty() && second.value.type == Value::Number
            ? second.value.number - first.value.number : 1;
        first.value = Value::numeric(first.value.number + step * interval);
    } else if (first.value.type == Value::Text && first.formula.isEmpty()) {
        const auto match = SeriesSuffix.match(first.value.text);
        if (match.hasMatch()) {
            const auto prefix = first.value.text.left(match.capturedStart());
            first.value.text = prefix + QString::number(match.capturedView(1).toLongLong() + step)
                .rightJustified(match.capturedLength(1), u'0');
        }
    }
    return first;
}

QFont cellFont(const CellStyle &style)
{
    return QFont(style.family.isEmpty() ? u"Arial"_s : style.family, qRound(style.pointSize),
                 style.bold ? QFont::Bold : QFont::Normal, style.italic);
}

bool hasTableHeaders(const Sheet &sheet, Range area)
{
    QSet<QString> headers;
    for (int column = area.first.column; column <= area.last.column; ++column) {
        const auto cell = sheet.cell({area.first.row, column});
        if (cell.formula.isEmpty() && cell.value.type == Value::Text && !cell.value.text.trimmed().isEmpty())
            headers.insert(cell.value.text.trimmed().left(255).toCaseFolded());
    }
    return headers.size() == area.last.column - area.first.column + 1;
}

void addTable(Workbook &book, Range area, const QString &theme, bool header)
{
    QSet<QString> names;
    for (const auto &sheet : std::as_const(book.sheets)) {
        for (const auto &table : sheet.tables)
            names.insert(table.name.toCaseFolded());
    }
    int index = 1;
    while (names.contains(u"table%1"_s.arg(index)))
        ++index;
    auto &target = book.sheets[book.active];
    target.tables.append({area, u"Table%1"_s.arg(index), theme, header, true});
    if (header && area.last.row > area.first.row && !target.filter.range.isValid())
        target.filter.range = area;
}

}

void SpreadsheetEditor::toggleFormatPainter()
{
    finishEditing();
    if (m_book.protectedDocument)
        return;
    if (!m_paintStyles.isEmpty()) {
        m_paintStyles.clear();
        m_view->setGridToolActive(false);
        emit selectionUpdated();
        return;
    }
    m_paintSource = selection();
    if (!m_paintSource.isValid() || m_paintSource.size() > AreaLimit)
        return;
    m_borderTool = BorderTool::None;
    for (int row = m_paintSource.first.row; row <= m_paintSource.last.row; ++row) {
        for (int column = m_paintSource.first.column; column <= m_paintSource.last.column; ++column)
            m_paintStyles.append(m_book.style(sheet().cell({row, column}).style));
    }
    m_view->setGridToolActive(true);
    emit notice(uiText(u"选择要应用格式的区域，按 Esc 取消。"));
    emit selectionUpdated();
}

void SpreadsheetEditor::setBorderTool(BorderTool tool, Border line)
{
    m_borderTool = m_book.protectedDocument ? BorderTool::None : tool;
    m_borderToolLine = std::move(line);
    if (m_borderTool != BorderTool::None) {
        m_paintStyles.clear();
        emit notice(uiText(u"点击边缘或拖选区域，按 Esc 退出边框工具。"));
    }
    m_view->setGridToolActive(m_borderTool != BorderTool::None || !m_paintStyles.isEmpty());
    emit selectionUpdated();
}

void SpreadsheetEditor::finishSelectionGesture(const QPoint &position)
{
    if (m_book.protectedDocument)
        return;
    auto area = selection();
    if (!area.isValid() || area.size() > AreaLimit)
        return;
    if (!m_paintStyles.isEmpty()) {
        const auto styles = std::exchange(m_paintStyles, {});
        m_view->setGridToolActive(false);
        const int columns = m_paintSource.last.column - m_paintSource.first.column + 1;
        const int rows = m_paintSource.last.row - m_paintSource.first.row + 1;
        if (area.size() == 1)
            area.last = {qMin(MaxRows - 1, area.first.row + rows - 1),
                         qMin(MaxColumns - 1, area.first.column + columns - 1)};
        QList<CellChange> changes;
        for (int row = area.first.row; row <= area.last.row; ++row) {
            for (int column = area.first.column; column <= area.last.column; ++column) {
                const auto style = styles.at(((row - area.first.row) % rows) * columns + (column - area.first.column) % columns);
                const Address at{row, column};
                auto cell = sheet().cell(at);
                const auto before = cell;
                cell.style = m_book.registerStyle(style);
                changes.append({at, before, cell});
            }
        }
        pushChanges(uiText(u"格式刷"), std::move(changes));
        emit selectionUpdated();
        return;
    }
    if (m_borderTool == BorderTool::None)
        return;
    if (m_borderTool == BorderTool::Grid) {
        applyBorder(BorderMode::All, m_borderToolLine);
    } else if (m_view->selectedRange().size() == 1) {
        const auto rect = m_view->cellRectInViewport(area.first);
        const std::array<int, 4> distances{qAbs(position.y() - rect.top()), qAbs(position.x() - rect.right()),
                                           qAbs(position.y() - rect.bottom()), qAbs(position.x() - rect.left())};
        const int side = int(std::min_element(distances.begin(), distances.end()) - distances.begin());
        applyBorder(BorderMode::Custom, m_borderTool == BorderTool::Erase ? Border{} : m_borderToolLine, {}, {side});
    } else {
        applyBorder(m_borderTool == BorderTool::Erase ? BorderMode::None : BorderMode::Outside, m_borderToolLine);
    }
}

void SpreadsheetEditor::applyBorder(BorderMode mode, Border line, Border bottom, QSet<int> custom)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto area = sheet().expandThroughMerges(selection());
    if (!area.isValid() || area.size() > AreaLimit) {
        emit notice(uiText(u"请选择要设置边框的连续区域。"));
        return;
    }
    if (bottom.line.isEmpty())
        bottom = line;
    QSet<int> edges;
    switch (mode) {
    case BorderMode::All: edges = {0, 1, 2, 3, 4, 5}; break;
    case BorderMode::None: edges = {0, 1, 2, 3, 4, 5, 6, 7}; line = {}; bottom = {}; break;
    case BorderMode::Outside: edges = {0, 1, 2, 3}; break;
    case BorderMode::Inside: edges = {4, 5}; break;
    case BorderMode::Top: edges = {0}; break;
    case BorderMode::Right: edges = {1}; break;
    case BorderMode::Bottom: edges = {2}; break;
    case BorderMode::Left: edges = {3}; break;
    case BorderMode::TopBottom: edges = {0, 2}; break;
    case BorderMode::Custom: edges = std::move(custom); break;
    }
    static constexpr Border CellStyle::*sides[] = {&CellStyle::top, &CellStyle::right, &CellStyle::bottom, &CellStyle::left};
    static constexpr Address steps[] = {{-1, 0}, {0, 1}, {1, 0}, {0, -1}};
    QMap<CellKey, CellStyle> styled;
    const auto styleAt = [&](Address at) -> CellStyle & {
        auto it = styled.find(at.key());
        if (it == styled.end())
            it = styled.insert(at.key(), m_book.style(sheet().cell(at).style));
        return it.value();
    };
    const auto write = [&](Address at, int side, const Border &stroke) {
        if (m_book.style(sheet().cell(at).style).*sides[side] != stroke || styled.contains(at.key()))
            styleAt(at).*sides[side] = stroke;
        const Address next{at.row + steps[side].row, at.column + steps[side].column};
        const int opposite = (side + 2) % 4;
        if (next.isValid() && (area.contains(next) || !(m_book.style(sheet().cell(next).style).*sides[opposite]).line.isEmpty())) {
            if (m_book.style(sheet().cell(next).style).*sides[opposite] != stroke || styled.contains(next.key()))
                styleAt(next).*sides[opposite] = stroke;
        }
    };
    for (int row = area.first.row; row <= area.last.row; ++row) {
        for (int column = area.first.column; column <= area.last.column; ++column) {
            const Address at{row, column};
            const auto *merge = sheet().mergeAt(at);
            if (edges.contains(0) && row == area.first.row) write(at, 0, line);
            if (edges.contains(1) && column == area.last.column) write(at, 1, line);
            if (edges.contains(2) && row == area.last.row) write(at, 2, bottom);
            if (edges.contains(3) && column == area.first.column) write(at, 3, line);
            if (edges.contains(4) && row < area.last.row && (!merge || row == merge->last.row || mode == BorderMode::None))
                write(at, 2, line);
            if (edges.contains(5) && column < area.last.column && (!merge || column == merge->last.column || mode == BorderMode::None))
                write(at, 1, line);
            if ((!merge || merge->first == at) && (edges.contains(6) || edges.contains(7))) {
                auto &style = styleAt(at);
                if (edges.contains(6)) style.diagonalDown = !line.line.isEmpty();
                if (edges.contains(7)) style.diagonalUp = !line.line.isEmpty();
                style.diagonal = style.diagonalDown || style.diagonalUp ? (line.line.isEmpty() ? style.diagonal : line) : Border{};
            }
            if (merge && merge->first == at) {
                if (merge->last.column != column && edges.contains(merge->last.column == area.last.column ? 1 : 5))
                    styleAt(at).right = line;
                if (merge->last.row != row && edges.contains(merge->last.row == area.last.row ? 2 : 4))
                    styleAt(at).bottom = merge->last.row == area.last.row ? bottom : line;
            }
        }
    }
    QList<CellChange> changes;
    for (auto it = styled.cbegin(); it != styled.cend(); ++it) {
        const auto at = Address::fromKey(it.key());
        auto cell = sheet().cell(at);
        const auto before = cell;
        cell.style = m_book.registerStyle(it.value());
        changes.append({at, before, cell});
    }
    pushChanges(uiText(u"设置边框"), std::move(changes));
}

void SpreadsheetEditor::fill(FillDirection direction)
{
    if (m_book.protectedDocument || !finishEditing(true))
        return;
    auto area = selection();
    const bool series = direction == FillDirection::Series;
    const bool vertical = direction == FillDirection::Down || direction == FillDirection::Up
        || (series && area.last.row > area.first.row);
    const bool backwards = direction == FillDirection::Up || direction == FillDirection::Left;
    if (area.isValid() && !series) {
        if (vertical) {
            int &source = backwards ? area.last.row : area.first.row;
            const int step = backwards ? 1 : -1;
            if (area.first.row == area.last.row) {
                source += step;
                while (source >= 0 && source < MaxRows && m_filteredRows.contains(source))
                    source += step;
            } else {
                while (area.first.row <= area.last.row && m_filteredRows.contains(source))
                    source -= step;
            }
        } else if (area.first.column == area.last.column) {
            if (backwards)
                ++area.last.column;
            else
                --area.first.column;
        }
    }
    if (area.size() < 2 || area.size() > AreaLimit || sheet().intersectsMerge(area)) {
        emit notice(uiText(u"请选择可填充的连续区域。"));
        return;
    }

    QList<CellChange> changes;
    for (int row = area.first.row; row <= area.last.row; ++row) {
        if (!series && m_filteredRows.contains(row))
            continue;
        for (int column = area.first.column; column <= area.last.column; ++column) {
            const Address to{row, column};
            const Address from{vertical ? (backwards ? area.last.row : area.first.row) : row,
                vertical ? column : (backwards ? area.last.column : area.first.column)};
            if (from == to)
                continue;
            auto cell = transferred(sheet().cell(from), from, to);
            const auto before = sheet().cell(to);
            cell.comments = before.comments;
            if (series) {
                const Address next{from.row + int(vertical), from.column + int(!vertical)};
                cell = seriesCell(std::move(cell), sheet().cell(next), vertical ? row - from.row : column - from.column);
            }
            changes.append({to, before, std::move(cell)});
        }
    }
    pushChanges(series ? uiText(u"填充序列") : uiText(u"填充单元格"), std::move(changes));
}

void SpreadsheetEditor::fillFromSelection(Range source, Range destination, bool vertical)
{
    if (m_book.protectedDocument || !source.isValid() || !destination.isValid() || source == destination)
        return;
    if (destination.size() > AreaLimit || sheet().intersectsMerge(destination)) {
        emit notice(uiText(u"填充区域不能包含合并单元格，最多支持 200,000 个单元格。"));
        return;
    }

    const int first = vertical ? source.first.row : source.first.column;
    const int last = vertical ? source.last.row : source.last.column;
    const int length = last - first + 1;
    const int firstLane = vertical ? source.first.column : source.first.row;
    const int lastLane = vertical ? source.last.column : source.last.row;
    const int begin = vertical ? destination.first.row : destination.first.column;
    const int end = vertical ? destination.last.row : destination.last.column;
    const bool backwards = begin < first;
    QList<CellChange> changes;
    changes.reserve(destination.size() - source.size());
    for (int lane = firstLane; lane <= lastLane; ++lane) {
        const auto at = [&](int position) { return vertical ? Address{position, lane} : Address{lane, position}; };
        const auto initial = sheet().cell(at(first));
        const auto final = sheet().cell(at(last));
        const auto initialSuffix = SeriesSuffix.match(initial.value.text);
        const auto finalSuffix = SeriesSuffix.match(final.value.text);
        const auto prefix = initialSuffix.hasMatch() ? initial.value.text.left(initialSuffix.capturedStart()) : QString{};
        bool numeric = true;
        bool textSeries = initialSuffix.hasMatch();
        for (int position = first; position <= last && (numeric || textSeries); ++position) {
            const auto seed = sheet().cell(at(position));
            numeric &= seed.formula.isEmpty() && seed.value.type == Value::Number;
            if (textSeries) {
                const auto suffix = SeriesSuffix.match(seed.value.text);
                textSeries = seed.formula.isEmpty() && seed.value.type == Value::Text
                    && suffix.hasMatch() && seed.value.text.left(suffix.capturedStart()) == prefix;
            }
        }
        const double numericStep = length > 1 ? (final.value.number - initial.value.number) / (length - 1)
            : numberFormatKind(m_book.style(initial.style).numberFormat) == NumberFormatKind::Percent ? 0.01 : 1.0;
        const double initialNumber = initialSuffix.capturedView(1).toDouble();
        const double textStep = length > 1 ? (finalSuffix.capturedView(1).toDouble() - initialNumber) / (length - 1) : 1.0;
        for (int position = backwards ? begin : last + 1; position <= (backwards ? first - 1 : end); ++position) {
            const int offset = position - first;
            const auto from = at(first + (offset % length + length) % length);
            const auto to = at(position);
            auto after = transferred(sheet().cell(from), from, to);
            const auto before = sheet().cell(to);
            after.note = before.note;
            after.noteAuthor = before.noteAuthor;
            after.comments = before.comments;
            if (numeric) {
                const double value = initial.value.number + offset * numericStep;
                if (std::isfinite(value))
                    after.value = Value::numeric(value);
            } else if (textSeries) {
                const auto suffix = qRound64(initialNumber + offset * textStep);
                const auto sign = suffix < 0 ? u"-"_s : QString{};
                after.value = Value::string(prefix + sign + QString::number(qAbs(suffix))
                    .rightJustified(initialSuffix.capturedLength(1), u'0'));
            }
            changes.append({to, before, std::move(after)});
        }
    }
    const auto active = m_view->currentAddress();
    pushChanges(uiText(u"拖拽填充"), std::move(changes));
    m_view->selectRanges({destination}, active, backwards ? destination.first : destination.last);
}

void SpreadsheetEditor::autoSum(const QString &function)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto area = selection();
    if (!area.isValid() || area.size() > AreaLimit || sheet().intersectsMerge(area))
        return;
    const auto make = [&](Address target, Range source, QList<CellChange> &changes) {
        const auto before = sheet().cell(target);
        if (!target.isValid() || before.hasContent() || sheet().mergeAt(target) || !source.isValid())
            return false;
        auto cell = before;
        cell.formula = u"%1(%2)"_s.arg(function, source.name());
        changes.append({target, before, cell});
        return true;
    };
    QList<CellChange> changes;
    if (area.size() == 1) {
        const auto target = area.first;
        const auto scan = [&](bool rows) {
            auto start = target;
            auto end = target;
            auto &axis = rows ? start.row : start.column;
            auto &limit = rows ? end.row : end.column;
            --limit;
            axis = limit;
            while (axis >= 0) {
                if (calculatedValue(sheet().cell(start), m_results, m_book.active, start).type != Value::Number)
                    break;
                --axis;
            }
            ++axis;
            return Range{start, end};
        };
        auto above = scan(true);
        if (!above.isValid())
            above = scan(false);
        if (!make(target, above, changes)) {
            insertFunction(function);
            return;
        }
    } else {
        const bool horizontal = area.first.row == area.last.row;
        bool emptyEnd = true;
        for (int col = area.first.column; col <= area.last.column; ++col) {
            if (!horizontal || col == area.last.column)
                emptyEnd &= !sheet().cell({area.last.row, col}).hasContent();
        }
        const int end = (horizontal ? area.last.column : area.last.row) + int(!emptyEnd);
        const int first = horizontal ? area.first.row : area.first.column;
        const int last = horizontal ? area.last.row : area.last.column;
        for (int i = first; i <= last; ++i) {
            const Address target = horizontal ? Address{i, end} : Address{end, i};
            const Range source = horizontal ? Range{{i, area.first.column}, {i, end - 1}}
                                            : Range{{area.first.row, i}, {end - 1, i}};
            if (!make(target, source, changes)) {
                emit notice(uiText(u"请为结果留出空白单元格。"));
                return;
            }
        }
    }
    const Range destination{changes.first().address, changes.last().address};
    rememberFunction(function);
    pushChanges(uiText(u"自动计算"), std::move(changes));
    m_view->selectRange(destination);
}

void SpreadsheetEditor::appendRows()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto area = selection();
    if (!area.isValid())
        return;
    auto next = m_book;
    const int count = area.last.row - area.first.row + 1;
    if (next.shiftSheet(next.active, Sheet::Axis::Row, area.last.row + 1, count) == Sheet::ShiftResult::Changed)
        pushWorkbook(uiText(u"在下方追加行"), std::move(next));
    else
        emit notice(uiText(u"追加行会超出工作表范围。"));
}

void SpreadsheetEditor::dimensionSize(bool rows, bool autoFit)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto selected = selection();
    if (!selected.isValid())
        return;
    const int first = rows ? selected.first.row : selected.first.column;
    const int last = rows ? selected.last.row : selected.last.column;
    if (last - first >= AreaLimit)
        return;
    const auto &source = rows ? sheet().rowHeights : sheet().columnWidths;
    const int fallback = rows ? sheet().defaultRowHeight : sheet().defaultColumnWidth;
    int size = 0;
    if (!autoFit) {
        bool ok = false;
        size = QInputDialog::getInt(this, rows ? uiText(u"行高") : uiText(u"列宽"), uiText(u"尺寸（像素）"),
                                   source.value(first, fallback), 5, rows ? 546 : 1790, 1, &ok);
        if (!ok)
            return;
    }
    QMap<int, int> fitted;
    if (autoFit) {
        const Range used = rows ? Range{{first, 0}, {last, MaxColumns - 1}}
                                : Range{{0, first}, {MaxRows - 1, last}};
        forEachCell(sheet(), used, [&](Address address, const Cell &cell) {
            if (!cell.hasContent() || sheet().mergeAt(address))
                return;
            const auto &style = m_book.style(cell.style);
            const auto value = calculatedValue(cell, m_results, m_book.active, address);
            const auto text = displayValue(value, style, m_book.date1904);
            const QFontMetricsF fm(cellFont(style));
            const qreal indent = style.indent * fm.horizontalAdvance(u"   "_s);
            const auto measure = rows
                ? measuredRowHeight(address, style, value)
                : fm.boundingRect(QRectF(), 0, text).width() + indent + 14;
            const int index = rows ? address.row : address.column;
            fitted.insert(index, qMax(fitted.value(index), qBound(5, qCeil(measure), rows ? 546 : 1790)));
        });
    }
    auto next = m_book;
    auto &target = next.sheets[next.active];
    auto &sizes = rows ? target.rowHeights : target.columnWidths;
    for (int index = first; index <= last; ++index)
        sizes.insert(index, autoFit ? fitted.value(index, fallback) : size);
    if (sizes != source)
        pushWorkbook(rows ? uiText(u"设置行高") : uiText(u"设置列宽"), std::move(next));
}

int SpreadsheetEditor::measuredRowHeight(Address address, const CellStyle &style, const Value &value) const
{
    const auto text = displayValue(value, style, m_book.date1904);
    if (text.isEmpty() || sheet().mergeAt(address))
        return 0;
    const QFontMetricsF metrics(cellFont(style));
    const int width = sheet().columnWidths.value(address.column, sheet().defaultColumnWidth);
    const qreal indent = style.indent * metrics.horizontalAdvance(u"   "_s);
    const auto bounds = metrics.boundingRect(QRectF(0, 0, qMax(1.0, width - indent - 12), 0),
                                            style.wrap ? Qt::TextWordWrap : 0, text);
    qreal height = bounds.height();
    if (style.rotation == 255) {
        height = metrics.lineSpacing() * text.toUcs4().size();
    } else if (style.rotation) {
        const double radians = qDegreesToRadians(double(style.rotation));
        height = qAbs(std::sin(radians)) * bounds.width() + qAbs(std::cos(radians)) * bounds.height();
    }
    return qBound(5, qCeil(height) + (style.doubleUnderline ? 7 : 5), 546);
}

void SpreadsheetEditor::goToDialog()
{
    finishEditing();
    bool ok = false;
    const auto address = QInputDialog::getText(this, uiText(u"定位"), uiText(u"单元格或区域地址"), QLineEdit::Normal,
                                              selection().name(), &ok);
    if (ok)
        goTo(address);
}

void SpreadsheetEditor::selectKind(SelectKind kind)
{
    finishEditing();
    auto bounds = m_view->selectedRanges();
    if (bounds.size() == 1 && bounds.first().size() == 1 && sheet().usedRange().isValid())
        bounds = {sheet().usedRange()};
    QItemSelection found;
    QSet<CellKey> visited;
    const auto visit = [&](Address address, const Cell &cell) {
        const bool accepted = kind == SelectKind::Formulas ? !cell.formula.isEmpty()
            : kind == SelectKind::Constants ? cell.formula.isEmpty() && cell.hasContent() : !cell.hasContent();
        if (!accepted || visited.contains(address.key()))
            return;
        visited.insert(address.key());
        const auto *merge = sheet().mergeAt(address);
        const auto end = merge ? merge->last : address;
        found.select(m_model->index(address.row, address.column), m_model->index(end.row, end.column));
    };
    for (const auto &area : bounds) {
        if (kind == SelectKind::Blanks) {
            if (area.size() > AreaLimit) {
                emit notice(uiText(u"请选择范围后定位空值。"));
                return;
            }
            for (int row = area.first.row; row <= area.last.row; ++row) {
                for (int column = area.first.column; column <= area.last.column; ++column) {
                    const auto at = sheet().anchor({row, column});
                    visit(at, sheet().cell(at));
                }
            }
        } else {
            forEachCell(sheet(), area, [&](Address at, const Cell &cell) {
                if (sheet().anchor(at) == at)
                    visit(at, cell);
            });
        }
    }
    if (found.isEmpty()) {
        emit notice(uiText(u"没有找到匹配的单元格。"));
        return;
    }
    const auto first = found.first().topLeft();
    m_view->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
    m_view->selectionModel()->select(found, QItemSelectionModel::ClearAndSelect);
    m_view->scrollTo(first);
    focusGrid();
}

void SpreadsheetEditor::trimSelection()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    QList<CellChange> changes;
    static const QRegularExpression spaces(u"[ \\t]+"_s);
    QSet<CellKey> seen;
    for (const auto &area : m_view->selectedRanges()) {
        forEachCell(sheet(), area, [&](Address address, const Cell &cell) {
            if (cell.value.type != Value::Text || seen.contains(address.key()))
                return;
            seen.insert(address.key());
            auto next = cell;
            next.value.text = cell.value.text.trimmed().replace(spaces, u" "_s);
            changes.append({address, cell, next});
        });
    }
    pushChanges(uiText(u"清理文本空格"), std::move(changes));
}

void SpreadsheetEditor::showReferences()
{
    finishEditing();
    const auto at = sheet().anchor(m_view->currentAddress());
    const auto refs = formulaReferences(sheet().cell(at).formula);
    QMessageBox::information(this, uiText(u"公式引用"),
        refs.isEmpty() ? uiText(u"当前单元格没有可显示的引用。") : refs.join(u'\n'));
}

void SpreadsheetEditor::condition(ConditionalFormat::Kind kind)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto areas = m_view->selectedRanges();
    if (areas.isEmpty())
        return;
    ConditionalFormat rule;
    rule.kind = kind;
    if (kind == ConditionalFormat::Kind::Text) {
        bool ok = false;
        rule.text = QInputDialog::getText(this, uiText(u"文本包含"), uiText(u"要匹配的文字"), QLineEdit::Normal, {}, &ok);
        if (!ok || rule.text.isEmpty())
            return;
    } else if (kind != ConditionalFormat::Kind::Duplicate && kind != ConditionalFormat::Kind::ColorScale) {
        QDialog dialog(this);
        dialog.setWindowTitle(uiText(u"单元格条件"));
        auto *layout = new QFormLayout(&dialog);
        auto *first = new QLineEdit(&dialog);
        auto *second = new QLineEdit(&dialog);
        layout->addRow(kind == ConditionalFormat::Kind::Between ? uiText(u"下限") : uiText(u"比较数值"), first);
        if (kind == ConditionalFormat::Kind::Between)
            layout->addRow(uiText(u"上限"), second);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        bool ok = false;
        rule.first = first->text().toDouble(&ok);
        if (!ok || !std::isfinite(rule.first)) {
            emit notice(uiText(u"请输入有效数值。"));
            return;
        }
        if (kind == ConditionalFormat::Kind::Between) {
            rule.second = second->text().toDouble(&ok);
            if (!ok || !std::isfinite(rule.second) || rule.second < rule.first) {
                emit notice(uiText(u"请输入有效上下限，上限不能小于下限。"));
                return;
            }
        }
    }
    auto next = m_book;
    auto &rules = next.sheets[next.active].conditionalFormats;
    for (const auto &range : areas) {
        rule.range = range;
        rules.prepend(rule);
    }
    pushWorkbook(uiText(u"添加条件格式"), std::move(next));
}

void SpreadsheetEditor::clearConditions(bool wholeSheet)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto next = m_book;
    auto &rules = next.sheets[next.active].conditionalFormats;
    rules = wholeSheet ? QList<ConditionalFormat>{} : conditionsOutside(rules, m_view->selectedRanges());
    if (rules != sheet().conditionalFormats)
        pushWorkbook(uiText(u"清除条件格式"), std::move(next));
}

void SpreadsheetEditor::tableStyle(const QString &theme)
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto area = selection();
    if (area.size() == 1)
        area = currentRegion(sheet(), area.first);
    if (!area.isValid() || area.size() > AreaLimit || sheet().intersectsMerge(area)) {
        emit notice(uiText(u"请选择可套用格式的连续表格区域。"));
        return;
    }
    auto next = m_book;
    auto &target = next.sheets[next.active];
    auto matching = target.tables.end();
    for (auto it = target.tables.begin(); it != target.tables.end(); ++it) {
        if (it->range == area)
            matching = it;
        else if (it->range.intersects(area)) {
            emit notice(uiText(u"所选区域与已有表格重叠。"));
            return;
        }
    }
    if (matching != target.tables.end()) {
        if (matching->theme == theme)
            return;
        matching->theme = theme;
    } else {
        addTable(next, area, theme, hasTableHeaders(target, area));
    }
    pushWorkbook(uiText(u"套用表格格式"), std::move(next));
}

void SpreadsheetEditor::insertTable()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    auto area = selection();
    if (area.size() == 1)
        area = currentRegion(sheet(), area.first);

    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"创建表格"));
    auto *layout = new QFormLayout(&dialog);
    auto *reference = new QLineEdit(area.name(), &dialog);
    reference->setObjectName(u"insertTableRange"_s);
    reference->setMinimumWidth(260);
    layout->addRow(uiText(u"表格区域"), reference);
    auto *headers = new QCheckBox(uiText(u"首行为标题"), &dialog);
    headers->setObjectName(u"insertTableHeaders"_s);
    headers->setChecked(area.isValid() && area.first.row < area.last.row && hasTableHeaders(sheet(), area));
    layout->addRow(headers);
    auto *message = new QLabel(&dialog);
    message->setWordWrap(true);
    message->setStyleSheet(u"color: #a12929"_s);
    message->hide();
    layout->addRow(message);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        area = Range::parse(reference->text().trimmed());
        QString error;
        if (!area.isValid() || area.size() > AreaLimit)
            error = uiText(u"请输入有效的连续区域，例如 A1:D10。");
        else if (sheet().intersectsMerge(area))
            error = uiText(u"表格区域中包含合并单元格。");
        else if (std::any_of(sheet().tables.cbegin(), sheet().tables.cend(), [area](const StyledTable &table) {
            return table.range.intersects(area);
        }))
            error = uiText(u"所选区域与已有表格重叠。");
        else if (headers->isChecked() && (area.first.row == area.last.row || !hasTableHeaders(sheet(), area)))
            error = uiText(u"请为每列填写不同的文字标题，并保留至少一行数据区域。");
        if (error.isEmpty()) {
            dialog.accept();
        } else {
            message->setText(error);
            message->show();
            reference->setFocus();
        }
    });
    reference->selectAll();
    reference->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto next = m_book;
    addTable(next, area, u"TableStyleMedium4"_s, headers->isChecked());
    pushWorkbook(uiText(u"创建表格"), std::move(next));
    m_view->selectRange(area);
}

void SpreadsheetEditor::updateFilteredRows()
{
    const auto hidden = filteredRows(sheet(), m_results, m_book.active, {}, m_book.date1904);
    if (hidden != m_filteredRows) {
        m_filteredRows = hidden;
        m_view->applyGeometry(sheet(), m_filteredRows);
    }
}

void SpreadsheetEditor::filterSelection()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto area = selection();
    if (sheet().filter.range.isValid()) {
        if (area.isValid() && sheet().filter.range.contains(area.first) && sheet().filter.range.contains(area.last))
            filterColumn(area.first.column);
        else
            pushFilter(uiText(u"取消筛选"), {});
        return;
    }
    const auto range = area.size() == 1 ? currentRegion(sheet(), area.first) : area;
    if (!range.isValid() || range.first.row == range.last.row || sheet().intersectsMerge(range)) {
        emit notice(uiText(u"请选择含有标题和数据的连续区域。"));
        return;
    }
    pushFilter(uiText(u"启用筛选"), AutoFilter{.range = range});
    filterColumn(qBound(range.first.column, area.first.column, range.last.column));
}

void SpreadsheetEditor::filterColumn(int column)
{
    finishEditing();
    const auto &filter = sheet().filter;
    if (m_book.protectedDocument || !filter.range.isValid() || column < filter.range.first.column || column > filter.range.last.column)
        return;
    QSet<QString> distinct;
    const auto dateGroups = dateFilterKeys(filter.dates.value(column));
    auto selected = filter.values.value(column);
    for (int row = filter.range.first.row + 1; row <= filter.range.last.row; ++row) {
        const Address at{row, column};
        const auto cell = sheet().cells().constFind(at.key());
        const auto value = cell == sheet().cells().cend() ? Value{} : calculatedValue(cell.value(), m_results, m_book.active, at);
        const auto key = value.display();
        distinct.insert(key);
        if (matchesDateFilter(value, dateGroups, m_book.date1904))
            selected.insert(key);
        if (distinct.size() > AreaLimit) {
            emit notice(uiText(u"此列的不同值超过 200,000 个，请使用条件筛选。"));
            filterConditions(column);
            return;
        }
    }
    if (!filter.values.contains(column) && dateGroups.isEmpty())
        selected = distinct;
    else
        selected.intersect(distinct);
    auto keys = distinct.values();
    keys.sort(Qt::CaseInsensitive);
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"筛选 %1 列").arg(columnName(column)));
    auto *layout = new QVBoxLayout(&dialog);
    auto *all = new QCheckBox(uiText(u"全选"), &dialog);
    auto *search = new QLineEdit(&dialog);
    search->setPlaceholderText(uiText(u"搜索筛选值"));
    auto *items = new QListView(&dialog);
    items->setObjectName(u"filterValues"_s);
    items->setUniformItemSizes(true);
    items->setLayoutMode(QListView::Batched);
    auto *valuesModel = new FilterValuesModel(std::move(keys), selected, items);
    auto *matches = new QSortFilterProxyModel(items);
    matches->setSourceModel(valuesModel);
    matches->setFilterCaseSensitivity(Qt::CaseInsensitive);
    matches->setDynamicSortFilter(false);
    items->setModel(matches);
    all->setChecked(selected == distinct);
    connect(all, &QCheckBox::toggled, &dialog, [matches, valuesModel](bool check) {
        valuesModel->checkMatches(*matches, check);
    });
    connect(search, &QLineEdit::textChanged, matches, &QSortFilterProxyModel::setFilterFixedString);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *custom = buttons->addButton(uiText(u"条件筛选…"), QDialogButtonBox::ActionRole);
    auto *clearColumn = buttons->addButton(uiText(u"清除此列"), QDialogButtonBox::ActionRole);
    clearColumn->setEnabled(filter.hasColumn(column));
    bool configureConditions = false;
    connect(custom, &QPushButton::clicked, &dialog, [&] {
        configureConditions = true;
        dialog.reject();
    });
    connect(clearColumn, &QPushButton::clicked, &dialog, [&] {
        auto next = sheet().filter;
        next.clearColumn(column);
        pushFilter(uiText(u"清除筛选条件"), std::move(next));
        dialog.reject();
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(search);
    layout->addWidget(all);
    layout->addWidget(items);
    layout->addWidget(buttons);
    dialog.resize(320, 410);
    if (dialog.exec() != QDialog::Accepted) {
        if (configureConditions)
            filterConditions(column);
        return;
    }
    const auto &values = valuesModel->checked();
    if (values == selected && !filter.conditions.contains(column))
        return;
    if (values.isEmpty()) {
        emit notice(uiText(u"请至少保留一个筛选值。"));
        return;
    }
    auto next = sheet().filter;
    next.clearColumn(column);
    if (values != distinct)
        next.values.insert(column, values);
    pushFilter(uiText(u"按列筛选"), std::move(next));
}

void SpreadsheetEditor::clearFilter()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    if (!sheet().filter.isActive())
        return;
    pushFilter(uiText(u"清除筛选条件"), AutoFilter{.range = sheet().filter.range});
}

void SpreadsheetEditor::removeFilter()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    if (!sheet().filter.range.isValid())
        return;
    pushFilter(uiText(u"取消筛选"), {});
}

void SpreadsheetEditor::editNote()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto address = sheet().anchor(m_view->currentAddress());
    if (!address.isValid())
        return;
    const auto before = sheet().cell(address);
    bool ok = false;
    const auto note = QInputDialog::getMultiLineText(this, uiText(u"单元格注释"), address.name(), before.note, &ok);
    if (!ok)
        return;
    auto after = before;
    after.note = note.left(MaxCellText);
    after.noteAuthor = note.isEmpty() ? QString{} : before.noteAuthor.isEmpty() ? u"OwlOffice Spreadsheet"_s : before.noteAuthor;
    pushChanges(uiText(u"编辑注释"), {{address, before, after}});
}

void SpreadsheetEditor::formatCellsDialog()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto previous = currentStyle();
    auto value = currentValue();
    if (value.type == Value::Blank)
        value = Value::numeric(1234.56);
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"设置单元格格式"));
    auto *layout = new QFormLayout(&dialog);
    auto *code = new QLineEdit(previous.numberFormat, &dialog);
    code->setAccessibleName(uiText(u"数字格式代码"));
    code->setPlaceholderText(uiText(u"常规"));
    code->setMinimumWidth(265);
    auto *sample = new QLabel(&dialog);
    sample->setObjectName(u"numberFormatSample"_s);
    sample->setTextFormat(Qt::PlainText);
    sample->setWordWrap(true);
    const auto updateSample = [sample, value, date1904 = m_book.date1904](const QString &format) {
        sample->setText(displayValue(value, CellStyle{.numberFormat = format.trimmed()}, date1904));
    };
    connect(code, &QLineEdit::textChanged, &dialog, updateSample);
    updateSample(code->text());
    layout->addRow(uiText(u"格式代码"), code);
    layout->addRow(uiText(u"示例"), sample);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addRow(buttons);
    code->selectAll();
    code->setFocus();
    if (dialog.exec() == QDialog::Accepted) {
        const auto selected = code->text().trimmed();
        format(uiText(u"设置数字格式"), [&](CellStyle &style) { style.numberFormat = selected; });
    }
}

}
