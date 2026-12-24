#pragma once

#include "io/xlsx/XlsxFile.h"
#include "io/WorkbookDraft.h"
#include "io/csv/DelimitedText.h"

#include <QFutureWatcher>
#include <QMainWindow>
#include <QTimer>

class QAction;
class QLabel;
class QMenu;

namespace hump {

class SpreadsheetEditor;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr, QString draftDirectory = {});
    ~MainWindow() override;
    bool openPath(const QString &path);
    void recoverDrafts(bool reportEmpty = false);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void newWorkbook();
    void chooseWorkbook();
    void populateRecentWorkbooks(QMenu &menu);
    bool saveWorkbook(bool saveAs = false);
    bool saveCsvToPath(const QString &path);
    void finishSave(const QString &path);
    bool confirmLeave();
    void updateTitle();

    struct DraftWrite
    {
        std::shared_ptr<DraftSlot> slot;
        QString error;
    };
    void scheduleDraft();
    void saveDraft();
    void draftWriteFinished();
    void discardCurrentDraft();
    std::shared_ptr<DraftSlot> chooseDraft(const QList<DraftEntry> &entries, bool openingOriginal);
    bool restoreDraft(std::shared_ptr<DraftSlot> slot);
    void draftNotice(const QString &message);

    SpreadsheetEditor *m_editor;
    QLabel *m_compatibility;
    QAction *m_save;
    QAction *m_saveAs;
    QString m_path;
    QString m_source;
    QString m_draftOrigin;
    DraftStore m_drafts;
    std::shared_ptr<DraftSlot> m_draftSlot;
    QTimer m_draftTimer;
    QFutureWatcher<DraftWrite> m_draftWorker;
    bool m_draftPending = false;
    bool m_draftWriting = false;
    bool m_reportedDraftFailure = false;
    bool m_recovered = false;
    XlsxSource m_xlsxSource;
    std::optional<CsvSource> m_csvSource;
    quint64 m_savedWorkbookEditRevision = 0;
    bool m_opening = false;
    bool m_saving = false;
    bool m_confirmingLeave = false;
};

}
