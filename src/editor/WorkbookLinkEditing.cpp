#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"
#include "editor/SheetView.h"
#include "formula/References.h"
#include "io/xlsx/XlsxFile.h"
#include "model/CellInput.h"
#include "model/NumberFormat.h"
#include "ui/window/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr QStringView SourceFilter = u"Excel 工作簿 (*.xlsx)";

bool sameFile(const QString &first, const QString &second)
{
    if (first.isEmpty() || second.isEmpty())
        return false;
    const QFileInfo a(first);
    const QFileInfo b(second);
    if (a.absoluteFilePath() == b.absoluteFilePath())
        return true;
    const auto resolved = a.canonicalFilePath();
    return !resolved.isEmpty() && resolved == b.canonicalFilePath();
}

WorkbookLink snapshotLink(const QString &target, const Workbook &source)
{
    WorkbookLink link;
    link.target = target;
    const auto values = calculate(source);
    for (int index = 0; index < source.sheets.size(); ++index) {
        const auto &sheet = source.sheets.at(index);
        LinkedSheet snapshot{sheet.name, {}, true};
        for (auto it = sheet.cells().cbegin(); it != sheet.cells().cend(); ++it) {
            const auto value = calculatedValue(it.value(), values, index, Address::fromKey(it.key()));
            if (value.type != Value::Blank)
                snapshot.cells.insert(it.key(), value);
        }
        link.sheets.append(std::move(snapshot));
    }
    return link;
}

QString resolvedLinkPath(const Workbook &book, const WorkbookLink &link)
{
    return localWorkbookLinkPath(loadWorkbookLinkTarget(link.target, book.filePath));
}

bool loadSource(const QString &path, const Workbook &destination, Workbook &source, QString &error)
{
    if (sameFile(path, destination.filePath)) {
        error = uiText(u"请选择当前工作簿以外的源文件。");
        return false;
    }
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isFile() || info.suffix().compare(u"xlsx", Qt::CaseInsensitive) != 0) {
        error = uiText(u"找不到可读取的本地 XLSX 源文件。");
        return false;
    }
    return readXlsx(path, source, error);
}

int linkForTarget(const Workbook &book, const QString &target)
{
    const auto local = localWorkbookLinkPath(target);
    for (int index = 0; index < book.links.size(); ++index) {
        const auto &link = book.links.at(index);
        if (loadWorkbookLinkTarget(link.target, book.filePath) == target
            || sameFile(local, resolvedLinkPath(book, link)))
            return index;
    }
    return -1;
}

QString absoluteAddress(Address address)
{
    return u'$' + columnName(address.column) + u'$' + QString::number(address.row + 1);
}

QString absoluteRange(Range range)
{
    const auto first = absoluteAddress(range.first);
    return range.first == range.last ? first : first + u':' + absoluteAddress(range.last);
}

}

std::optional<QString> SpreadsheetEditor::resolveWorkbookFormula(Workbook &next, const QString &text, bool &unavailable)
{
    bool ambiguous = false;
    bool invalidIndex = false;
    const auto stored = rewriteExternalReferences(text, [&](const FormulaReference &ref) -> QString {
        if (ref.linkIndex() >= 0) {
            invalidIndex |= ref.linkIndex() >= next.links.size();
            return {};
        }
        const auto target = workbookLinkTarget(ref.directory + ref.workbook, next.filePath);
        const auto local = localWorkbookLinkPath(target);
        if (sameFile(local, next.filePath))
            return u'\'' + QString(ref.sheet).replace(u"'"_s, u"''"_s) + u"'!"_s;
        int index = linkForTarget(next, target);
        if (index < 0 && ref.directory.isEmpty()) {
            for (int candidate = 0; candidate < next.links.size(); ++candidate) {
                const auto path = workbookLinkDisplayPath(next.links.at(candidate).target);
                if (path.section(u'/', -1).compare(ref.workbook, Qt::CaseInsensitive) != 0)
                    continue;
                if (index >= 0) {
                    ambiguous = true;
                    return {};
                }
                index = candidate;
            }
        }
        if (index < 0) {
            Workbook source;
            QString error;
            index = int(next.links.size());
            if (loadSource(local, next, source, error)) {
                next.links.append(snapshotLink(target, source));
            } else {
                unavailable = true;
                WorkbookLink link;
                link.target = target;
                link.sheets.append({ref.sheet, {}, false});
                next.links.append(std::move(link));
            }
        }
        return externalQualifier(QString::number(index + 1), ref.sheet);
    });
    if (ambiguous || invalidIndex) {
        emit notice(ambiguous ? uiText(u"有多个同名的源工作簿。请输入完整路径，或从「插入工作簿引用」选择源文件。")
                              : uiText(u"找不到该工作簿链接。请输入源文件名，或从「插入工作簿引用」选择源文件。"));
        return std::nullopt;
    }
    return stored;
}

std::optional<bool> SpreadsheetEditor::editWorkbookFormula(Address address, const QString &text)
{
    auto next = m_book;
    bool unavailable = false;
    const auto stored = resolveWorkbookFormula(next, text, unavailable);
    if (!stored) {
        updateSelection();
        return false;
    }
    if (*stored == text && next.links.size() == m_book.links.size())
        return std::nullopt;
    const auto before = sheet().cell(address);
    const auto after = inputCell(next, before, *stored);
    if (before != after || next.links.size() != m_book.links.size()) {
        if (!validateCellChanges({{address, before, after}}, &next)) {
            updateSelection();
            return false;
        }
        next.sheets[next.active].setCell(address, after);
        pushWorkbook(uiText(u"编辑工作簿引用"), std::move(next));
    }
    if (unavailable)
        emit notice(uiText(u"无法读取源文件。可在「工作簿链接」中刷新或更改源。"));
    return true;
}

void SpreadsheetEditor::insertWorkbookReference()
{
    if (m_book.protectedDocument)
        return;
    const auto destination = sheet().anchor(m_view->currentAddress());
    if (!destination.isValid())
        return;
    const bool hasDraft = m_formula->isModified() && m_formula->text().startsWith(u'=');
    const auto draft = hasDraft ? m_formula->text() : QString{};
    const int start = m_formula->hasSelectedText() ? m_formula->selectionStart() : m_formula->cursorPosition();
    const auto replaceLength = m_formula->selectedText().size();
    if (hasDraft)
        m_formula->setModified(false);
    else
        finishEditing();
    bool inserted = false;
    const auto restoreDraft = qScopeGuard([&] {
        if (hasDraft && !inserted) {
            m_formula->setFocus();
            m_formula->setText(draft);
            m_formula->setSelection(start, int(replaceLength));
            m_formula->setModified(true);
        }
    });
    const auto sourcePath = QFileDialog::getOpenFileName(this, uiText(u"选择源工作簿"), m_book.filePath, uiText(SourceFilter));
    if (sourcePath.isEmpty())
        return;
    Workbook source;
    QString error;
    if (!loadSource(sourcePath, m_book, source, error)) {
        QMessageBox::warning(this, uiText(u"无法打开源工作簿"), error);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"选取工作簿引用 · %1").arg(QFileInfo(sourcePath).fileName()));
    dialog.resize(850, 480);
    auto *layout = new QVBoxLayout(&dialog);
    auto *prompt = new QLabel(hasDraft ? uiText(u"在源工作簿中选择单元格或连续区域，插入到正在编辑的公式。")
                                       : uiText(u"在源工作簿中选择单元格或连续区域，为选中的源单元格建立链接。"), &dialog);
    prompt->setWordWrap(true);
    layout->addWidget(prompt);
    auto *preview = new SpreadsheetEditor(&dialog);
    preview->setObjectName(u"workbookLinkSourcePreview"_s);
    auto viewOnly = source;
    viewOnly.protectedDocument = true;
    preview->setWorkbook(std::move(viewOnly));
    layout->addWidget(preview, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *accept = buttons->addButton(uiText(u"插入引用"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    const auto rangeSelected = [preview] {
        const auto *grid = preview->findChild<SheetView *>();
        return grid && grid->selectedRanges().size() == 1 && preview->selection().isValid();
    };
    connect(preview, &SpreadsheetEditor::selectionUpdated, &dialog, [=] { accept->setEnabled(rangeSelected()); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (rangeSelected())
            dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted)
        return;

    const auto range = preview->selection();
    const auto name = preview->workbook().sheets.at(preview->workbook().active).name;
    if (hasDraft) {
        const QFileInfo info(sourcePath);
        const auto prefix = externalQualifier(info.fileName(), name, info.absolutePath() + u'/');
        auto text = draft;
        const auto span = referenceAt(draft, start);
        const auto begin = span && !replaceLength ? span->start : start;
        const auto length = span && !replaceLength ? span->end - span->start : replaceLength;
        const auto reference = prefix + absoluteRange(range);
        if (text.size() - length + reference.size() > MaxCellText) {
            emit notice(uiText(u"插入引用后公式超过单元格长度上限。"));
            return;
        }
        text.replace(begin, length, reference);
        m_formula->setFocus();
        m_formula->setText(text);
        m_formula->setCursorPosition(int(begin + reference.size()));
        m_formula->setModified(true);
        inserted = true;
        return;
    }

    const Range output{destination, {destination.row + range.last.row - range.first.row,
                                     destination.column + range.last.column - range.first.column}};
    if (!output.isValid() || output.size() > EditLimit || (output.size() > 1 && sheet().intersectsMerge(output))) {
        emit notice(uiText(u"请选择可容纳链接区域的目标单元格。"));
        return;
    }
    bool occupied = false;
    forEachCell(sheet(), output, [&](Address, const Cell &cell) { occupied |= cell.hasContent(); });
    if (occupied && QMessageBox::question(this, uiText(u"替换单元格内容"),
        uiText(u"目标区域 %1 已有内容。要用工作簿链接替换它吗？").arg(output.name()),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;

    auto next = m_book;
    const auto target = workbookLinkTarget(sourcePath);
    int index = linkForTarget(next, target);
    if (index < 0) {
        index = int(next.links.size());
        next.links.append(snapshotLink(target, source));
    } else if (next.links.at(index).originalPart.isEmpty()) {
        next.links[index] = snapshotLink(target, source);
    }
    const auto prefix = externalQualifier(QString::number(index + 1), name);
    auto &sheet = next.sheets[next.active];
    for (int row = output.first.row; row <= output.last.row; ++row) {
        for (int column = output.first.column; column <= output.last.column; ++column) {
            const Address at{row, column};
            const Address from{range.first.row + row - output.first.row, range.first.column + column - output.first.column};
            auto cell = sheet.cell(at);
            if (numberFormatKind(next.style(cell.style).numberFormat) == NumberFormatKind::Text) {
                auto style = next.style(cell.style);
                style.numberFormat.clear();
                cell.style = next.registerStyle(style);
            }
            sheet.setCell(at, inputCell(next, cell, u'=' + prefix + absoluteAddress(from)));
        }
    }
    pushWorkbook(uiText(u"插入工作簿引用"), std::move(next));
    m_view->selectRange(output);
    focusGrid();
}

bool SpreadsheetEditor::refreshWorkbookLinks(const QList<int> &indices)
{
    if (m_book.protectedDocument)
        return false;
    finishEditing();
    auto next = m_book;
    QStringList failures;
    int refreshed = 0;
    for (const int index : indices) {
        auto &link = next.links[index];
        if (!link.originalPart.isEmpty()) {
            failures.append(uiText(u"链接 %1 含有需由 Excel 更新的扩展数据。").arg(index + 1));
            continue;
        }
        const auto path = resolvedLinkPath(next, link);
        Workbook source;
        QString error;
        if (!loadSource(path, next, source, error)) {
            failures.append(u"%1：%2"_s.arg(workbookLinkDisplayPath(link.target), error));
            continue;
        }
        link = snapshotLink(workbookLinkTarget(path), source);
        ++refreshed;
    }
    if (next.links != m_book.links)
        pushWorkbook(uiText(u"刷新工作簿链接"), std::move(next));
    if (!failures.isEmpty()) {
        QMessageBox::information(this, uiText(u"工作簿链接刷新结果"),
            uiText(u"已刷新 %1 个链接。以下链接继续使用最近保存的值。\n\n%2").arg(refreshed).arg(failures.join(u'\n')));
    } else if (refreshed) {
        emit notice(uiText(u"已刷新 %1 个工作簿链接。").arg(refreshed));
    }
    return refreshed > 0;
}

bool SpreadsheetEditor::changeWorkbookLinkSource(int index)
{
    if (m_book.protectedDocument || !m_book.links.at(index).originalPart.isEmpty())
        return false;
    const auto path = QFileDialog::getOpenFileName(this, uiText(u"更改链接源"), resolvedLinkPath(m_book, m_book.links.at(index)), uiText(SourceFilter));
    if (path.isEmpty())
        return false;
    Workbook source;
    QString error;
    if (!loadSource(path, m_book, source, error)) {
        QMessageBox::warning(this, uiText(u"无法更改链接源"), error);
        return false;
    }
    auto next = m_book;
    next.links[index] = snapshotLink(workbookLinkTarget(path), source);
    pushWorkbook(uiText(u"更改工作簿链接源"), std::move(next));
    return true;
}

void SpreadsheetEditor::breakWorkbookLink(int index)
{
    if (m_book.protectedDocument || std::ranges::any_of(m_book.links, [](const WorkbookLink &link) {
        return !link.originalPart.isEmpty();
    }))
        return;
    if (QMessageBox::question(this, uiText(u"断开工作簿链接"),
        uiText(u"引用此工作簿的公式将转换成当前值。是否继续？"),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    finishEditing();
    auto next = m_book;
    for (int sheetIndex = 0; sheetIndex < m_book.sheets.size(); ++sheetIndex) {
        auto &target = next.sheets[sheetIndex];
        const auto &cells = m_book.sheets.at(sheetIndex).cells();
        for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
            if (!it->formula.contains(u'['))
                continue;
            const auto address = Address::fromKey(it.key());
            auto cell = it.value();
            bool linked = false;
            const auto updated = rewriteExternalReferences(cell.formula, [index, &linked](const FormulaReference &ref) -> QString {
                linked |= ref.linkIndex() == index;
                return ref.linkIndex() > index ? externalQualifier(QString::number(ref.linkIndex()), ref.sheet) : QString{};
            });
            if (linked) {
                cell.value = calculatedValue(cell, m_results, sheetIndex, address);
                cell.formula.clear();
                cell.savedResult = {};
            } else {
                cell.formula = updated;
            }
            if (cell != it.value())
                target.setCell(address, std::move(cell));
        }
    }
    next.links.removeAt(index);
    pushWorkbook(uiText(u"断开工作簿链接"), std::move(next));
}

void SpreadsheetEditor::manageWorkbookLinks()
{
    finishEditing();
    QDialog dialog(this);
    dialog.setWindowTitle(uiText(u"工作簿链接"));
    dialog.resize(700, 350);
    auto *layout = new QVBoxLayout(&dialog);
    auto *list = new QListWidget(&dialog);
    list->setObjectName(u"workbookLinksList"_s);
    list->setAccessibleName(uiText(u"源工作簿"));
    layout->addWidget(list, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *all = buttons->addButton(uiText(u"刷新全部"), QDialogButtonBox::ActionRole);
    auto *refresh = buttons->addButton(uiText(u"刷新"), QDialogButtonBox::ActionRole);
    auto *change = buttons->addButton(uiText(u"更改源"), QDialogButtonBox::ActionRole);
    auto *open = buttons->addButton(uiText(u"打开源"), QDialogButtonBox::ActionRole);
    auto *unlink = buttons->addButton(uiText(u"断开链接"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    const auto sync = [&](int index) {
        const bool valid = index >= 0 && index < m_book.links.size();
        const bool editable = valid && !m_book.protectedDocument && m_book.links.at(index).originalPart.isEmpty();
        all->setEnabled(!m_book.protectedDocument && std::ranges::any_of(m_book.links, [](const WorkbookLink &link) {
            return link.originalPart.isEmpty();
        }));
        refresh->setEnabled(editable);
        change->setEnabled(editable);
        open->setEnabled(valid && !resolvedLinkPath(m_book, m_book.links.at(index)).isEmpty());
        unlink->setEnabled(editable && std::ranges::all_of(m_book.links, [](const WorkbookLink &link) {
            return link.originalPart.isEmpty();
        }));
    };
    const auto reload = [&] {
        const int prior = list->currentRow();
        list->clear();
        for (const auto &link : std::as_const(m_book.links)) {
            const auto path = workbookLinkDisplayPath(link.target);
            auto *item = new QListWidgetItem(path.isEmpty() ? uiText(u"其他外部链接") : path, list);
            item->setToolTip(path);
        }
        if (list->count() > 0)
            list->setCurrentRow(qBound(0, prior, list->count() - 1));
        sync(list->currentRow());
    };
    connect(list, &QListWidget::currentRowChanged, &dialog, sync);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(all, &QPushButton::clicked, &dialog, [&] {
        QList<int> indices;
        for (int index = 0; index < m_book.links.size(); ++index)
            indices.append(index);
        refreshWorkbookLinks(indices);
        reload();
    });
    connect(refresh, &QPushButton::clicked, &dialog, [&] { refreshWorkbookLinks({list->currentRow()}); reload(); });
    connect(change, &QPushButton::clicked, &dialog, [&] { changeWorkbookLinkSource(list->currentRow()); reload(); });
    connect(unlink, &QPushButton::clicked, &dialog, [&] { breakWorkbookLink(list->currentRow()); reload(); });
    // Defer opening another window until the modal link manager closes.
    connect(open, &QPushButton::clicked, &dialog, &QDialog::accept);
    reload();
    if (dialog.exec() == QDialog::Accepted) {
        const auto path = resolvedLinkPath(m_book, m_book.links.at(list->currentRow()));
        auto *window = new MainWindow;
        window->setAttribute(Qt::WA_DeleteOnClose);
        if (window->openPath(path))
            window->show();
        else
            window->deleteLater();
    }
}

}
