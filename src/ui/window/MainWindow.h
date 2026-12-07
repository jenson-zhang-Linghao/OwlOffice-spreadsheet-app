#pragma once

#include <QMainWindow>

class QAction;
class QLabel;
class QMenu;

namespace hump {

class SpreadsheetEditor;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    bool openPath(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void newWorkbook();
    void chooseWorkbook();
    void populateRecentWorkbooks(QMenu &menu);
    bool saveWorkbook(bool saveAs = false);
    bool confirmLeave();
    void updateTitle();

    SpreadsheetEditor *m_editor;
    QLabel *m_compatibility;
    QAction *m_save;
    QAction *m_saveAs;
    QString m_path;
    QString m_source;
};

}
