// open_with.cpp — 编辑器探测与启动
#include "open_with.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

#include "log.h"
#include "settings_data.h"

namespace v233 {
namespace openwith {
namespace {

struct FormatRule {
    const char* ext;        // ".psd"
    const char* primary;    // 首选 exe 名（App Paths 里查这个）
    const char* secondary;  // 次选（可能为空）
};

// 映射表见 docs/11 §3.1。顺序即优先级。
const FormatRule kRules[] = {
    {".psd",  "Photoshop.exe",   "AffinityPhoto.exe"},
    {".psb",  "Photoshop.exe",   "AffinityPhoto.exe"},
    {".ai",   "Illustrator.exe", "AffinityDesigner.exe"},
    {".pdf",  "Acrobat.exe",     "Illustrator.exe"},
    {".eps",  "Illustrator.exe", ""},
    {".svg",  "Illustrator.exe", "Inkscape.exe"},
    {".ase",  "Aseprite.exe",    ""},
    {".sai",  "sai.exe",         "sai2.exe"},
    {".fbx",  "blender.exe",     ""},
    {".png",  "Photoshop.exe",   ""},
    {".jpg",  "Photoshop.exe",   ""},
    {".jpeg", "Photoshop.exe",   ""},
    {".webp", "Photoshop.exe",   ""},
    {".tif",  "Photoshop.exe",   ""},
    {".tiff", "Photoshop.exe",   ""},
};

const FormatRule* RuleFor(const QString& ext) {
    for (const auto& r : kRules) {
        if (ext.compare(QString::fromLatin1(r.ext), Qt::CaseInsensitive) == 0) return &r;
    }
    return nullptr;
}

// 内置候选目录：App Paths 查不到时的兜底（Adobe 不一定登记 App Paths）
QStringList KnownLocations(const QString& exeName) {
    QStringList roots = {
        QStringLiteral("C:/Program Files"),
        QStringLiteral("C:/Program Files (x86)"),
    };
    const QString programFiles = qEnvironmentVariable("ProgramFiles");
    const QString programFilesX86 = qEnvironmentVariable("ProgramFiles(x86)");
    if (!programFiles.isEmpty()) roots.prepend(programFiles);
    if (!programFilesX86.isEmpty()) roots.append(programFilesX86);

    // Adobe 的版本目录：Adobe Photoshop 2024 / Adobe Illustrator 2024 ...
    static const char* kAdobeProducts[] = {"Adobe Photoshop", "Adobe Illustrator",
                                           "Adobe Acrobat"};
    QStringList hits;
    for (const QString& root : roots) {
        // 直接命中（如 Aseprite 装在 Program Files\Aseprite）
        QString direct = root + QLatin1Char('/') + exeName;
        if (QFileInfo::exists(direct)) hits << direct;

        for (const char* product : kAdobeProducts) {
            QDir dir(root + QLatin1Char('/') + QString::fromLatin1(product));
            if (!dir.exists()) continue;
            const QStringList subs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString& sub : subs) {
                // 版本目录里通常再套一层
                const QString p1 = dir.absolutePath() + QLatin1Char('/') + sub +
                                   QLatin1Char('/') + exeName;
                if (QFileInfo::exists(p1)) hits << p1;
                const QString p2 = dir.absolutePath() + QLatin1Char('/') + sub +
                                   QStringLiteral("/Contents/Windows/") + exeName;
                if (QFileInfo::exists(p2)) hits << p2;
            }
        }
    }
    // 去重保序
    QStringList out;
    for (const QString& h : hits) {
        if (!out.contains(h, Qt::CaseInsensitive)) out << h;
    }
    return out;
}

// 1) App Paths 注册表三层
QString FromAppPaths(const QString& exeName) {
    const QString paths[] = {
        QStringLiteral("HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exeName,
        QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exeName,
        QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exeName,
    };
    for (const QString& key : paths) {
        QSettings s(key, QSettings::NativeFormat);
        const QString val = s.value(QStringLiteral("Default")).toString().trimmed();
        if (!val.isEmpty()) {
            // 去掉可能带的引号
            QString cleaned = val;
            if (cleaned.startsWith(QLatin1Char('"'))) cleaned = cleaned.mid(1);
            const int q = cleaned.indexOf(QLatin1Char('"'));
            if (q > 0) cleaned = cleaned.left(q);
            if (QFileInfo::exists(cleaned)) return QDir::toNativeSeparators(cleaned);
        }
    }
    return QString();
}

QString DisplayNameFor(const QString& exePath) {
    const QFileInfo fi(exePath);
    QString base = fi.completeBaseName();  // Photoshop / Aseprite
    // 目录里带年份的（Adobe Photoshop 2024）用目录名补充
    const QString parent = fi.dir().dirName();
    if (parent.contains(QStringLiteral("20"))) {
        for (int i = 0; i + 4 <= parent.size(); ++i) {
            bool allDigits = true;
            for (int j = 0; j < 4; ++j) {
                if (!parent.at(i + j).isDigit()) { allDigits = false; break; }
            }
            if (allDigits) {
                base += QLatin1Char(' ') + parent.mid(i, 4);
                break;
            }
        }
    }
    return base;
}

// settings.ini 的 open/<ext> 覆盖
QString OverrideKey(const QString& ext) {
    QString e = ext;
    if (e.startsWith(QLatin1Char('.'))) e = e.mid(1);
    return QStringLiteral("open/") + e.toLower();
}

}  // namespace

QStringList SupportedExtensions() {
    QStringList out;
    for (const auto& r : kRules) out << QString::fromLatin1(r.ext);
    return out;
}

QString UserOverride(const QString& ext) {
    QSettings s(cfg::Config::IniPath(), QSettings::IniFormat);
    return s.value(OverrideKey(ext)).toString().trimmed();
}

void SetUserOverride(const QString& ext, const QString& exePath) {
    QSettings s(cfg::Config::IniPath(), QSettings::IniFormat);
    s.setValue(OverrideKey(ext), QDir::toNativeSeparators(exePath));
    s.sync();
    log::Info(QStringLiteral("openwith"),
              QStringLiteral("用户覆盖 %1 -> %2").arg(ext, exePath));
}

void ClearUserOverride(const QString& ext) {
    QSettings s(cfg::Config::IniPath(), QSettings::IniFormat);
    s.remove(OverrideKey(ext));
    s.sync();
}

Editor Find(const QString& ext) {
    Editor e;
    const FormatRule* rule = RuleFor(ext);
    if (!rule) return e;

    // 3) 用户覆盖优先（最高）
    const QString user = UserOverride(ext);
    if (!user.isEmpty() && QFileInfo::exists(user)) {
        e.exePath = user;
        e.displayName = DisplayNameFor(user) + QStringLiteral(" · 手动指定");
        e.fromUser = true;
        return e;
    }

    // 1) App Paths
    QString hit = FromAppPaths(QString::fromLatin1(rule->primary));
    if (hit.isEmpty() && rule->secondary[0]) {
        hit = FromAppPaths(QString::fromLatin1(rule->secondary));
    }
    if (hit.isEmpty()) {
        // 2) 内置候选目录
        const QStringList cands = KnownLocations(QString::fromLatin1(rule->primary));
        if (!cands.isEmpty()) hit = cands.first();
        else if (rule->secondary[0]) {
            const QStringList s2 = KnownLocations(QString::fromLatin1(rule->secondary));
            if (!s2.isEmpty()) hit = s2.first();
        }
    }
    if (!hit.isEmpty()) {
        e.exePath = hit;
        e.displayName = DisplayNameFor(hit);
    }
    return e;
}

QStringList Candidates(const QString& ext) {
    QStringList out;
    const FormatRule* rule = RuleFor(ext);
    if (!rule) return out;

    auto push = [&out](const QString& p) {
        if (p.isEmpty()) return;
        if (!out.contains(p, Qt::CaseInsensitive)) out << p;
    };

    const QString user = UserOverride(ext);
    if (!user.isEmpty() && QFileInfo::exists(user)) push(user);

    push(FromAppPaths(QString::fromLatin1(rule->primary)));
    if (rule->secondary[0]) push(FromAppPaths(QString::fromLatin1(rule->secondary)));

    for (const QString& p : KnownLocations(QString::fromLatin1(rule->primary))) push(p);
    if (rule->secondary[0]) {
        for (const QString& p : KnownLocations(QString::fromLatin1(rule->secondary))) push(p);
    }
    return out;
}

bool Launch(const QString& ext, const QString& filePath, QString* err) {
    if (!QFileInfo::exists(filePath)) {
        if (err) *err = QStringLiteral("文件不存在");
        return false;
    }
    const Editor e = Find(ext);
    if (e.exePath.isEmpty()) {
        if (err) {
            *err = QStringLiteral("本机没有能打开 %1 的编辑器").arg(ext);
        }
        return false;
    }

    // 绝对路径 + 参数分开传，绝不拼 cmd 命令行（注入风险）
    const bool ok = QProcess::startDetached(e.exePath, {QDir::toNativeSeparators(filePath)});
    if (!ok) {
        if (err) *err = QStringLiteral("启动失败：%1").arg(e.displayName);
        log::Warn(QStringLiteral("openwith"),
                  QStringLiteral("启动失败 %1 %2").arg(e.exePath, filePath));
        return false;
    }
    log::Info(QStringLiteral("openwith"),
              QStringLiteral("已启动 %1 打开 %2").arg(e.displayName, filePath));
    return true;
}

}  // namespace openwith
}  // namespace v233
