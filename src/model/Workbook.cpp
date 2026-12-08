#include "model/Workbook.h"
#include "ui/UiLanguage.h"
#include "formula/References.h"

#include <QRegularExpression>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

template<typename Rewrite>
void rewriteFormulas(Workbook &book, Rewrite rewrite)
{
    for (auto &sheet : book.sheets) {
        QList<std::pair<Address, Cell>> changes;
        const auto &cells = sheet.cells();
        for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
            if (it.value().formula.isEmpty())
                continue;
            auto updated = rewrite(it.value().formula, sheet.name);
            if (updated != it.value().formula) {
                auto cell = it.value();
                cell.formula = std::move(updated);
                changes.append({Address::fromKey(it.key()), std::move(cell)});
            }
        }
        for (auto &change : changes)
            sheet.setCell(change.first, std::move(change.second));
    }
}

template<typename Rewrite>
void rewriteChartReferences(Workbook &book, QStringView target, Rewrite rewrite)
{
    for (auto &sheet : book.sheets) {
        for (auto &chart : sheet.charts) {
            for (auto &series : chart.bindings) {
                const auto update = [&](ChartReference &reference, auto &cache) {
                    const auto name = reference.sheet.isEmpty() ? QStringView(sheet.name) : QStringView(reference.sheet);
                    if (reference.range.isValid() && name.compare(target, Qt::CaseInsensitive) == 0) {
                        rewrite(reference);
                        if (!reference.range.isValid())
                            cache.clear();
                    }
                };
                update(series.title, series.name);
                update(series.categories, series.categoryCache);
                update(series.values, series.valueCache);
            }
        }
    }
}

}

Workbook Workbook::blank()
{
    Workbook book;
    book.addSheet();
    return book;
}

int Workbook::sheetIndex(QStringView name) const
{
    for (int i = 0; i < sheets.size(); ++i) {
        if (name.compare(sheets[i].name, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

bool Workbook::isSheetVisible(int index) const
{
    return index >= 0 && index < sheets.size() && sheets.at(index).visibility == Sheet::Visible;
}

bool Workbook::ensureVisibleActiveSheet()
{
    if (isSheetVisible(active))
        return true;
    for (int index = 0; index < sheets.size(); ++index) {
        if (isSheetVisible(index)) {
            active = index;
            return true;
        }
    }
    active = -1;
    return false;
}

bool Workbook::setActiveSheet(int index)
{
    if (!isSheetVisible(index) || index == active)
        return false;
    active = index;
    return true;
}

int Workbook::addSheet(QString name)
{
    if (protectedDocument)
        return -1;
    name = name.isEmpty() ? nextSheetName() : name.trimmed();
    if (!validateSheetName(name).isEmpty())
        return -1;
    sheets.append(Sheet(std::move(name)));
    active = int(sheets.size() - 1);
    return active;
}

bool Workbook::renameSheet(int index, const QString &name)
{
    const auto next = name.trimmed();
    if (protectedDocument || index < 0 || index >= sheets.size() || sheets.at(index).name == next
        || !validateSheetName(next, index).isEmpty())
        return false;
    const auto previous = std::exchange(sheets[index].name, next);
    rewriteFormulas(*this, [&](const QString &formula, const QString &) {
        return renameFormulaSheet(formula, previous, next);
    });
    rewriteChartReferences(*this, previous, [&](ChartReference &reference) { reference.sheet = next; });
    return true;
}

bool Workbook::deleteSheet(int index)
{
    if (protectedDocument || index < 0 || index >= sheets.size())
        return false;
    const bool otherVisible = std::any_of(sheets.cbegin(), sheets.cend(), [&](const Sheet &sheet) {
        return &sheet != &sheets.at(index) && sheet.visibility == Sheet::Visible;
    });
    if (!otherVisible)
        return false;
    const auto deleted = sheets.takeAt(index).name;
    if (index < active)
        --active;
    if (active >= sheets.size())
        active = int(sheets.size() - 1);
    ensureVisibleActiveSheet();
    rewriteFormulas(*this, [&](const QString &formula, const QString &) {
        return renameFormulaSheet(formula, deleted, {});
    });
    rewriteChartReferences(*this, deleted, [](ChartReference &reference) { reference = {}; });
    return true;
}

bool Workbook::moveSheet(int from, int to)
{
    if (protectedDocument || from < 0 || from >= sheets.size() || to < 0 || to >= sheets.size() || from == to)
        return false;
    sheets.move(from, to);
    if (active == from)
        active = to;
    else if (from < active && to >= active)
        --active;
    else if (from > active && to <= active)
        ++active;
    return true;
}

bool Workbook::setSheetVisibility(int index, Sheet::Visibility visibility)
{
    if (protectedDocument || index < 0 || index >= sheets.size() || sheets.at(index).visibility == visibility)
        return false;
    if (visibility != Sheet::Visible && isSheetVisible(index)) {
        const auto visible = std::count_if(sheets.cbegin(), sheets.cend(), [](const Sheet &sheet) {
            return sheet.visibility == Sheet::Visible;
        });
        if (visible <= 1)
            return false;
    }
    sheets[index].visibility = visibility;
    ensureVisibleActiveSheet();
    return true;
}

Sheet::ShiftResult Workbook::shiftSheet(int index, Sheet::Axis axis, int first, int delta)
{
    if (protectedDocument)
        return Sheet::ShiftResult::ReadOnly;
    if (index < 0 || index >= sheets.size())
        return Sheet::ShiftResult::InvalidRange;
    auto &sheet = sheets[index];
    const auto result = sheet.shift(axis, first, delta);
    if (result == Sheet::ShiftResult::Changed) {
        const auto name = sheet.name;
        rewriteFormulas(*this, [&](const QString &formula, const QString &origin) {
            return changeFormulaAxis(formula, origin, name, axis == Sheet::Axis::Row, first, delta);
        });
        rewriteChartReferences(*this, name, [&](ChartReference &reference) {
            const auto formula = changeFormulaAxis(reference.range.name(), name, name, axis == Sheet::Axis::Row, first, delta);
            reference.range = Range::parse(formula);
        });
    }
    return result;
}

QString Workbook::nextSheetName() const
{
    for (int i = 1;; ++i) {
        const auto name = u"Sheet"_s + QString::number(i);
        if (sheetIndex(name) < 0)
            return name;
    }
}

QString Workbook::validateSheetName(const QString &name, int except) const
{
    static const QRegularExpression invalid(u"[\\[\\]:*?/\\\\\\x00-\\x1F]"_s);
    if (name.trimmed().isEmpty() || name.size() > 31 || invalid.match(name).hasMatch()
        || name.startsWith(u'\'') || name.endsWith(u'\'')
        || name.compare(u"History", Qt::CaseInsensitive) == 0)
        return uiText(u"工作表名称必须为 1 至 31 个字符，且符合 Excel 的命名规则。");
    for (const auto reserved : {u"__xld_checkmarks", u"__so_editables", u"__so_cell_marks"}) {
        if (name.compare(reserved, Qt::CaseInsensitive) == 0)
            return uiText(u"此名称保留给工作簿元数据。");
    }
    const auto index = sheetIndex(name);
    return index >= 0 && index != except ? uiText(u"工作表名称已存在。") : QString{};
}

const CellStyle &Workbook::style(int index) const
{
    static const CellStyle fallback;
    if (styles.isEmpty())
        return fallback;
    return styles.at(index >= 0 && index < styles.size() ? index : 0);
}

int Workbook::registerStyle(const CellStyle &style)
{
    const auto index = styles.indexOf(style);
    if (index >= 0)
        return int(index);
    styles.append(style);
    return int(styles.size() - 1);
}

}
