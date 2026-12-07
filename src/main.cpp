#include "ui/window/MainWindow.h"

#include <QApplication>
#include <QFileOpenEvent>
#include <QPointer>
#include <utility>

namespace {

class SpreadsheetApplication final : public QApplication
{
public:
    using QApplication::QApplication;

    void setWindow(hump::MainWindow &window)
    {
        m_window = &window;
        if (!m_pendingFile.isEmpty())
            window.openPath(std::exchange(m_pendingFile, {}));
        else if (arguments().size() > 1)
            window.openPath(arguments().at(1));
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() != QEvent::FileOpen)
            return QApplication::event(event);
        const auto path = static_cast<QFileOpenEvent *>(event)->file();
        if (path.isEmpty())
            return QApplication::event(event);
        if (m_window)
            m_window->openPath(path);
        else
            m_pendingFile = path;
        return true;
    }

private:
    QPointer<hump::MainWindow> m_window;
    QString m_pendingFile;
};

}

int main(int argc, char *argv[])
{
    SpreadsheetApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("HumpSpreadsheet"));
    app.setApplicationDisplayName(QStringLiteral("HumpSpreadsheet"));
    app.setOrganizationName(QStringLiteral("humpk-office"));
    app.setApplicationVersion(QStringLiteral(HUMP_SPREADSHEET_VERSION));
    hump::MainWindow window;
    app.setWindowIcon(window.windowIcon());
    window.show();
    app.setWindow(window);
    return app.exec();
}
