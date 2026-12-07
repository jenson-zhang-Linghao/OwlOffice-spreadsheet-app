#include "model/WorkbookLinks.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {
namespace {

const QRegularExpression WindowsDrive(u"^[a-z]:/"_s, QRegularExpression::CaseInsensitiveOption);

}

const LinkedSheet *WorkbookLink::sheet(QStringView name) const
{
    const auto found = std::find_if(sheets.cbegin(), sheets.cend(), [name](const LinkedSheet &entry) {
        return name.compare(entry.name, Qt::CaseInsensitive) == 0;
    });
    return found == sheets.cend() ? nullptr : &*found;
}

QString workbookLinkTarget(QString path, const QString &destination)
{
    if (path.isEmpty())
        return {};
    if (path.startsWith(u"file:", Qt::CaseInsensitive) || path.contains(u"://"))
        return QUrl(path).toString(QUrl::FullyEncoded);
    path.replace(u'\\', u'/');
    if (path.startsWith(u"//") || WindowsDrive.match(path).hasMatch())
        return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
    if (QDir::isRelativePath(path)) {
        if (destination.isEmpty()) {
            QUrl relative;
            relative.setPath(path);
            return relative.toString(QUrl::FullyEncoded);
        }
        path = QFileInfo(destination).absoluteDir().absoluteFilePath(path);
    }
    return QUrl::fromLocalFile(QDir::cleanPath(path)).toString(QUrl::FullyEncoded);
}

QString loadWorkbookLinkTarget(QString target, const QString &destination)
{
    if (target.startsWith(u"file:", Qt::CaseInsensitive))
        target.replace(u'\\', u'/');
    const auto decoded = QUrl::fromPercentEncoding(target.toUtf8());
    if (target.startsWith(u"file:", Qt::CaseInsensitive) || decoded.contains(u"://"))
        return QUrl::fromEncoded(target.toUtf8()).toString(QUrl::FullyEncoded);
    return workbookLinkTarget(decoded, destination);
}

QString localWorkbookLinkPath(const QString &target)
{
    const QUrl url(target);
    if (!url.isLocalFile() || (!url.host().isEmpty() && url.host() != u"localhost"))
        return {};
    const auto path = url.toLocalFile();
#ifndef Q_OS_WIN
    const auto withoutSlash = path.startsWith(u'/') ? path.sliced(1) : path;
    if (WindowsDrive.match(withoutSlash).hasMatch())
        return {};
#endif
    return path;
}

QString saveWorkbookLinkTarget(const QString &target, const QString &destination)
{
    const auto local = localWorkbookLinkPath(target);
    if (local.isEmpty())
        return target;
    const auto relative = QFileInfo(destination).absoluteDir().relativeFilePath(local);
    // Excel uses relative targets for files in the same folder or a child folder.
    if (relative != u".." && !relative.startsWith(u"../") && QDir::isRelativePath(relative)) {
        QUrl link;
        link.setPath(relative);
        return link.toString(QUrl::FullyEncoded);
    }
    return target;
}

QString workbookLinkDisplayPath(const QString &target)
{
    const QUrl url(target);
    return url.isLocalFile() ? url.toLocalFile() : url.toDisplayString(QUrl::PreferLocalFile);
}

}
