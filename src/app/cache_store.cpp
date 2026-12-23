#include "cache_store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QThreadPool>
#include <algorithm>
#include <atomic>

namespace v233::cache {
namespace {
bool SafeDirectory(const QString& path) {
    const QFileInfo info(path);
    return !path.isEmpty() && info.isDir() && !info.isSymLink() && !info.isJunction();
}

QList<QFileInfo> Entries(const QString& root) {
    QList<QFileInfo> files;
    if (!SafeDirectory(root)) return files;
    // Only generated names, never arbitrary .ai files, settings, logs or subtrees.
    for (const auto& dir : {QStringLiteral("thumbs"), QStringLiteral("ai")}) {
        const QString path = QDir(root).filePath(dir);
        if (!SafeDirectory(path)) continue;
        const QRegularExpression name(dir == QStringLiteral("ai")
            ? QStringLiteral("^[a-f0-9]{16}\\.(?:ai|bounds)$")
            : QStringLiteral("^[a-f0-9]{32}\\.png$"));
        const auto list = QDir(path).entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::NoSort);
        for (const auto& f : list)
            if (name.match(f.fileName()).hasMatch()) files.append(f);
    }
    return files;
}
}  // namespace

QString Root() {
    const QString base = qEnvironmentVariable("LOCALAPPDATA");
    return base.isEmpty() ? QString() : QDir(base).filePath(QStringLiteral("233View"));
}

QPair<qint64, int> Usage(const QString& root) {
    const auto files = Entries(root);
    qint64 bytes = 0;
    for (const auto& file : files) bytes += file.size();
    return {bytes, int(files.size())};
}

void Touch(const QString& path) {
    // Windows can disable last-access timestamps. Use the disposable PNG's
    // modification time as its last use, at most once per hour.
    const QFileInfo info(path);
    const auto now = QDateTime::currentDateTimeUtc();
    if (info.isSymLink() || info.lastModified().secsTo(now) < 3600) return;
    QFile file(path);
    if (file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
        file.setFileTime(now, QFileDevice::FileModificationTime);
}

qint64 Trim(const QString& root, qint64 limit, bool clear) {
    if (!SafeDirectory(root)) return 0;
    QLockFile lock(QDir(root).filePath(QStringLiteral("cache-trim.lock")));
    if (!lock.tryLock(1000)) return -1;
    auto files = Entries(root);
    qint64 bytes = 0;
    for (const auto& file : files) bytes += file.size();
    if (!clear && (limit <= 0 || bytes <= limit)) return bytes;
    std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
        return a.lastModified() < b.lastModified();
    });
    const qint64 target = clear ? 0 : limit * 4 / 5;
    for (const auto& file : files) {
        if (!clear && bytes <= target) break;
        const QFileInfo current(file.filePath());
        if (current.isSymLink() || current.size() != file.size() ||
            current.lastModified() != file.lastModified()) continue;
        if (QFile::remove(file.filePath())) bytes -= file.size();
    }
    return bytes;
}

void Schedule(int capMb) {
    static std::atomic_uint revision{0};
    const unsigned request = ++revision;
    const auto root = Root();
    if (root.isEmpty() || capMb <= 0) return;
    QThreadPool::globalInstance()->start([root, request, capMb] {
        if (request == revision.load()) Trim(root, qint64(capMb) * 1024 * 1024);
    });
}
}  // namespace v233::cache
