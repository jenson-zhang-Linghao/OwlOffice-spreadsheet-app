#include "ui/window/MainWindow.h"
#include "ui/UiLanguage.h"

#include <QApplication>
#include <QFileOpenEvent>
#include <QPointer>
#include <QTranslator>
#include <utility>
#include <utility>

namespace {

class ChineseDialogTranslator final : public QTranslator
{
public:
    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (qstrcmp(context, "QPlatformTheme") != 0 && qstrcmp(context, "QDialogButtonBox") != 0
            && qstrcmp(context, "QFileDialog") != 0 && qstrcmp(context, "QPrintPreviewDialog") != 0)
            return {};
        static constexpr std::pair<const char *, const char16_t *> labels[]{
            {"OK", u"确定"}, {"Cancel", u"取消"}, {"Save", u"保存"}, {"Discard", u"放弃修改"},
            {"Yes", u"是"}, {"No", u"否"}, {"&Yes", u"是"}, {"&No", u"否"}, {"Apply", u"应用"},
            {"Close", u"关闭"}, {"Open", u"打开"}, {"&Open", u"打开"}, {"&Save", u"保存"},
            {"Help", u"帮助"}, {"Restore Defaults", u"恢复默认值"}, {"Reset", u"重置"},
            {"File name:", u"文件名"}, {"Files of type:", u"文件类型"}, {"Look in:", u"位置"},
            {"Print", u"打印"}, {"Page Setup", u"页面设置"}, {"Zoom In", u"放大"}, {"Zoom Out", u"缩小"},
        };
        for (const auto &[english, chinese] : labels) {
            if (qstrcmp(source, english) == 0)
                return QString::fromUtf16(chinese);
        }
        return {};
    }

    bool isEmpty() const override { return false; }
};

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
    hump::setUiLanguage(hump::preferredUiLanguage());
    ChineseDialogTranslator dialogTranslator;
    if (hump::uiLanguage() == hump::UiLanguage::SimplifiedChinese)
        app.installTranslator(&dialogTranslator);
    hump::MainWindow window;
    app.setWindowIcon(window.windowIcon());
    window.show();
    app.setWindow(window);
    return app.exec();
}
