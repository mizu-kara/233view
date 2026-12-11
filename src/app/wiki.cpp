#include "wiki.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>

namespace v233 {
namespace wiki {
namespace {

// 依次尝试：exe 同级（dist 布局）→ 上一级（从 build/ 直接跑）→ 源码树
QString Resolve() {
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        exeDir + QStringLiteral("/wiki"),
        exeDir + QStringLiteral("/../wiki"),
        exeDir + QStringLiteral("/../../wiki"),
    };
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c + QStringLiteral("/index.html"))) {
            return QDir(c).absolutePath();
        }
    }
    return QString();
}

}  // namespace

QString Dir() { return Resolve(); }

QString IndexFile() {
    const QString d = Dir();
    return d.isEmpty() ? QString() : d + QStringLiteral("/index.html");
}

bool Available() { return !Dir().isEmpty(); }

bool OpenIndex() {
    const QString index = IndexFile();
    if (index.isEmpty()) return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(index));
}

bool OpenPage(const QString& extLowerNoDot) {
    const QString d = Dir();
    if (d.isEmpty()) return false;
    const QString page = d + QStringLiteral("/") + extLowerNoDot + QStringLiteral(".html");
    if (!QFileInfo::exists(page)) return OpenIndex();
    return QDesktopServices::openUrl(QUrl::fromLocalFile(page));
}

bool OpenFolder() {
    const QString d = Dir();
    if (d.isEmpty()) return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(d));
}

}  // namespace wiki
}  // namespace v233
