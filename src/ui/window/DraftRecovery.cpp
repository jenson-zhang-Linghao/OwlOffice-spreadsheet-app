#include "ui/window/MainWindow.h"
#include "editor/SpreadsheetEditor.h"
#include "ui/UiLanguage.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStatusBar>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

constexpr int DraftDelayMs = 650;
constexpr int RetryDelayMs = 10'000;

}

void MainWindow::scheduleDraft()
{
    if (!m_editor->hasUnsavedChanges()) {
        if (m_draftSlot)
            m_draftTimer.start(0);
        return;
    }
    m_draftPending = true;
    if (!m_draftWriting && !m_draftTimer.isActive())
        m_draftTimer.start(DraftDelayMs);
}

void MainWindow::saveDraft()
{
    if (!m_editor->hasUnsavedChanges()) {
        discardCurrentDraft();
        return;
    }
    if (!m_draftPending || m_draftWriting)
        return;
    QString error;
    if (!m_draftSlot)
        m_draftSlot = m_drafts.create(error);
    if (!m_draftSlot) {
        if (!m_reportedDraftFailure) {
            m_reportedDraftFailure = true;
            draftNotice(uiText(u"未能自动保存草稿：%1").arg(error));
        }
        m_draftTimer.start(RetryDelayMs);
        return;
    }

    m_draftPending = false;
    m_draftWriting = true;
    WorkbookDraft draft{m_editor->workbookForDraft(), m_editor->results(), m_draftOrigin,
                        m_editor->draftSelection(), m_editor->pendingCellInput()};
    m_draftWorker.setFuture(QtConcurrent::run([slot = m_draftSlot, draft = std::move(draft)] {
        DraftWrite outcome{slot, {}};
        if (!slot->save(draft, outcome.error) && outcome.error.isEmpty())
            outcome.error = uiText(u"无法写入草稿。");
        return outcome;
    }));
}

void MainWindow::draftWriteFinished()
{
    auto outcome = m_draftWorker.result();
    m_draftWriting = false;
    if (outcome.slot == m_draftSlot) {
        if (outcome.error.isEmpty()) {
            m_reportedDraftFailure = false;
        } else {
            if (!m_reportedDraftFailure)
                draftNotice(uiText(u"未能自动保存草稿：%1").arg(outcome.error));
            m_reportedDraftFailure = true;
            m_draftPending = true;
        }
    }
    if (m_draftPending)
        m_draftTimer.start(m_reportedDraftFailure ? RetryDelayMs : DraftDelayMs);
}

void MainWindow::discardCurrentDraft()
{
    m_draftTimer.stop();
    m_draftPending = false;
    m_reportedDraftFailure = false;
    if (auto slot = std::exchange(m_draftSlot, {})) {
        QString error;
        if (!slot->discard(error))
            draftNotice(uiText(u"未能移除本地草稿：%1").arg(error));
    }
}

void MainWindow::draftNotice(const QString &message)
{
    statusBar()->show();
    statusBar()->showMessage(message, 7500);
}

std::shared_ptr<DraftSlot> MainWindow::chooseDraft(const QList<DraftEntry> &entries, bool openingOriginal)
{
    QDialog dialog(this);
    dialog.setObjectName(u"draftRecoveryDialog"_s);
    dialog.setWindowTitle(uiText(u"恢复本地草稿"));
    dialog.resize(590, 290);
    auto *layout = new QVBoxLayout(&dialog);
    auto *message = new QLabel(uiText(u"选择草稿以恢复未保存的编辑。恢复后可另存为副本。"), &dialog);
    message->setWordWrap(true);
    layout->addWidget(message);
    auto *list = new QListWidget(&dialog);
    list->setObjectName(u"recoverableDrafts"_s);
    for (const auto &entry : entries) {
        const auto name = !entry.readable ? uiText(u"无法读取的本地草稿")
            : entry.originalPath.isEmpty() ? uiText(u"未命名工作簿") : entry.originalPath;
        const auto timestamp = QLocale().toString(entry.updated.toLocalTime(), QLocale::ShortFormat);
        auto *item = new QListWidgetItem(u"%1\n%2"_s.arg(name, timestamp), list);
        item->setToolTip(name);
        item->setData(Qt::UserRole, entry.id);
        item->setData(Qt::UserRole + 1, entry.readable);
    }
    layout->addWidget(list, 1);
    auto *buttons = new QDialogButtonBox(&dialog);
    auto *recover = buttons->addButton(uiText(u"恢复草稿"), QDialogButtonBox::AcceptRole);
    recover->setObjectName(u"restoreDraftButton"_s);
    auto *discard = buttons->addButton(uiText(u"丢弃草稿"), QDialogButtonBox::DestructiveRole);
    discard->setObjectName(u"discardDraftButton"_s);
    auto *later = buttons->addButton(uiText(openingOriginal ? u"打开原文件" : u"稍后处理"), QDialogButtonBox::RejectRole);
    later->setObjectName(u"deferDraftButton"_s);
    later->setDefault(true);
    layout->addWidget(buttons);
    const auto update = [&] {
        const auto *item = list->currentItem();
        recover->setEnabled(item && item->data(Qt::UserRole + 1).toBool());
        discard->setEnabled(item != nullptr);
    };
    connect(list, &QListWidget::currentItemChanged, &dialog, update);
    connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
    const auto claim = [&]() -> std::shared_ptr<DraftSlot> {
        const auto *item = list->currentItem();
        if (!item)
            return {};
        const auto slot = m_drafts.claim(item->data(Qt::UserRole).toString());
        if (!slot)
            message->setText(uiText(u"该草稿正在其他窗口中使用，请选择其他草稿。"));
        return slot;
    };
    std::shared_ptr<DraftSlot> chosen;
    connect(recover, &QPushButton::clicked, &dialog, [&] {
        if ((chosen = claim()))
            dialog.accept();
    });
    connect(list, &QListWidget::itemDoubleClicked, &dialog, [&] {
        if (recover->isEnabled())
            recover->click();
    });
    connect(discard, &QPushButton::clicked, &dialog, [&] {
        auto slot = claim();
        if (!slot)
            return;
        QString error;
        if (!slot->discard(error)) {
            message->setText(uiText(u"未能移除本地草稿：%1").arg(error));
            return;
        }
        delete list->takeItem(list->currentRow());
        if (list->count() == 0)
            dialog.reject();
    });
    list->setCurrentRow(0);
    update();
    dialog.exec();
    return chosen;
}

void MainWindow::recoverDrafts(bool reportEmpty)
{
    if (m_opening || m_saving || m_confirmingLeave)
        return;
    const auto entries = m_drafts.entries();
    if (entries.isEmpty()) {
        if (reportEmpty)
            draftNotice(uiText(u"没有可恢复的草稿。"));
        return;
    }
    std::shared_ptr<DraftSlot> slot;
    {
        const QScopedValueRollback opening(m_opening, true);
        slot = chooseDraft(entries, false);
    }
    if (slot && confirmLeave())
        restoreDraft(std::move(slot));
}

bool MainWindow::restoreDraft(std::shared_ptr<DraftSlot> slot)
{
    const QScopedValueRollback opening(m_opening, true);
    struct LoadedDraft { WorkbookDraft draft; QString error; bool success; };
    QProgressDialog progress(uiText(u"正在读取本地草稿…"), QString{}, 0, 0, this);
    progress.setWindowTitle(uiText(u"恢复本地草稿"));
    progress.setCancelButton(nullptr);
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(150);

    QEventLoop wait;
    QFutureWatcher<LoadedDraft> watcher;
    connect(&watcher, &QFutureWatcherBase::finished, &wait, &QEventLoop::quit);
    auto future = QtConcurrent::run([slot] {
        LoadedDraft loaded;
        loaded.success = slot->load(loaded.draft, loaded.error);
        return loaded;
    });
    watcher.setFuture(future);
    if (!future.isFinished()) {
        const bool editorEnabled = centralWidget()->isEnabled();
        const bool menuEnabled = menuBar()->isEnabled();
        centralWidget()->setEnabled(false);
        menuBar()->setEnabled(false);
        progress.setValue(0);
        wait.exec();
        progress.hide();
        menuBar()->setEnabled(menuEnabled);
        centralWidget()->setEnabled(editorEnabled);
    }
    auto loaded = future.takeResult();
    if (!loaded.success) {
        QMessageBox::warning(this, uiText(u"无法恢复草稿"), loaded.error);
        return false;
    }

    discardCurrentDraft();
    m_draftSlot = std::move(slot);
    m_source = m_draftOrigin = loaded.draft.originalPath;
    m_path.clear();
    m_xlsxSource = {};
    m_csvSource.reset();
    m_savedWorkbookEditRevision = 0;
    m_recovered = true;
    m_editor->setWorkbook(std::move(loaded.draft.book), std::move(loaded.draft.results));
    m_editor->history()->resetClean();
    m_editor->restoreDraftInput(loaded.draft.selection, loaded.draft.input);
    updateTitle();
    return true;
}

}
