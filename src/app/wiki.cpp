#include "wiki.h"

#include "branding.h"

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
    // wiki/base_url 非空 → 走在线基址（07 §4.5 的 WK-2 读取点，本版接通）；否则本地文件
    const QString base = branding::Get().wikiBaseUrl;
    if (!base.isEmpty()) {
        return QDesktopServices::openUrl(QUrl(base + QStringLiteral("/index.html")));
    }
    const QString index = IndexFile();
    if (index.isEmpty()) return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(index));
}

bool OpenPage(const QString& extLowerNoDot) {
    const QString base = branding::Get().wikiBaseUrl;
    if (!base.isEmpty()) {
        return QDesktopServices::openUrl(QUrl(base + QStringLiteral("/") +
                                              extLowerNoDot + QStringLiteral(".html")));
    }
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
