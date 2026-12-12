// log.cpp — 运行日志实现
#include "log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QTextStream>

namespace v233 {
namespace log {
namespace {

QString g_dir;           // 实际落盘目录（空 = 用 ResolveDir 现算）
QString g_path;          // 空 = 写不了，只走 OutputDebugString
bool g_initialized = false;
QMutex g_mutex;

constexpr qint64 kMaxBytes = 4ll * 1024 * 1024;  // 单文件上限，超了就换新

// 目录解析的唯一入口。必须和 Config::LogDir() 同源：
// 以前这里用 LOCALAPPDATA 环境变量、那边用 QStandardPaths，两处各算各的，
// 环境变量被改/缺失的启动环境下会分叉 —— 日志写到了 A，设置页打开的是 B，
// 用户就"拿不到 log"。现在两边都走 QStandardPaths，谁算都不会岔。
QString ResolveDir() {
    const QString override = qEnvironmentVariable("V233_LOG");
    if (!override.isEmpty()) return override;

    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (!base.isEmpty()) return base + QStringLiteral("/233View/logs");

    return QDir::homePath() + QStringLiteral("/.cache/233View/logs");
}

QString TodayFile(const QString& dir) {
    return dir + QStringLiteral("/app-%1.log")
                     .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd")));
}

bool Writable(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::Append | QIODevice::Text);
}

}  // namespace

void Init() {
    {
        // 只在确定路径时持锁；Write() 会自己加锁，
        // 这里必须先释放，否则同一线程二次加锁 = 死锁（QMutex 非递归）。
        QMutexLocker lock(&g_mutex);
        if (g_initialized) return;
        g_initialized = true;

        const QString dir = ResolveDir();
        QDir().mkpath(dir);

        QString path = TodayFile(dir);
        if (!Writable(path)) {
            // 主目录写不了（权限/沙箱）：退到临时目录，并让 Dir() 也指向它，
            // 否则设置页显示/打开的还是主目录，用户在那里永远找不到日志
            const QString fallback = QDir::tempPath() + QStringLiteral("/233View-logs");
            QDir().mkpath(fallback);
            const QString alt = TodayFile(fallback);
            if (Writable(alt)) {
                path = alt;
                g_dir = fallback;
            } else {
                path = QString();
            }
        } else {
            g_dir = dir;
        }
        g_path = path;
    }

    Write("INFO", QStringLiteral("app"),
          QStringLiteral("启动 233View %1  pid=%2  日志=%3")
              .arg(QCoreApplication::applicationVersion())
              .arg(QCoreApplication::applicationPid())
              .arg(g_path.isEmpty() ? QStringLiteral("(写不了，仅 OutputDebugString)")
                                    : g_path));
}

QString FilePath() {
    QMutexLocker lock(&g_mutex);
    return g_path;
}

// 实际写日志的目录。Init 前调用也能给出当前会决定用的目录（不落盘）。
// 设置页"打开日志文件夹"必须走这里，保证打开的就是日志真正在的地方。
QString Dir() {
    QMutexLocker lock(&g_mutex);
    return g_dir.isEmpty() ? ResolveDir() : g_dir;
}

void Write(const char* level, const QString& tag, const QString& message) {
    const QString line =
        QStringLiteral("%1 [%2] [%3] %4")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")))
            .arg(QString::fromLatin1(level).leftJustified(5))
            .arg(tag.leftJustified(8))
            .arg(message);

    OutputDebugStringW(reinterpret_cast<const wchar_t*>((line + QLatin1Char('\n')).utf16()));

    QMutexLocker lock(&g_mutex);
    if (g_path.isEmpty()) return;

    // 太大就轮转，避免日志无限长
    if (QFileInfo(g_path).size() > kMaxBytes) {
        const QString old = g_path + QStringLiteral(".1");
        QFile::remove(old);
        QFile::rename(g_path, old);
    }

    QFile f(g_path);
    if (!f.open(QIODevice::Append | QIODevice::Text)) return;
    QTextStream out(&f);
    out << line << '\n';
    out.flush();  // 每条都刷：崩了也留得下
}

void Info(const QString& tag, const QString& message) {
    Write("INFO", tag, message);
}

void Warn(const QString& tag, const QString& message) {
    Write("WARN", tag, message);
}

void Error(const QString& tag, const QString& message) {
    Write("ERROR", tag, message);
}

void Action(const QString& name, const QString& extra) {
    Write("INFO", QStringLiteral("action"),
          extra.isEmpty() ? name : name + QStringLiteral("  ") + extra);
}

}  // namespace log
}  // namespace v233
