// open_with.cpp — 编辑器探测与启动
#include "open_with.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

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

        // 新版 Adobe 布局：Program Files\Adobe\Adobe Photoshop 2027\Photoshop.exe
        // 只检查已知相对路径，绝不递归遍历整个安装目录
        // （Photoshop 单个目录有 8k+ 文件，递归会让每次探测卡几秒）。
        QDir adobe(root + QStringLiteral("/Adobe"));
        if (adobe.exists()) {
            const QString base = QFileInfo(exeName).completeBaseName();
            for (const QString& sub :
                 adobe.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                if (!sub.contains(base, Qt::CaseInsensitive)) continue;
                const QString dir = adobe.absoluteFilePath(sub);
                const QStringList rels = {
                    exeName,
                    QStringLiteral("/Support Files/Contents/Windows/") + exeName,
                    QStringLiteral("/Contents/Windows/") + exeName,
                    QStringLiteral("/Support Files/") + exeName,
                    QStringLiteral("/Acrobat/") + exeName,
                };
                for (const QString& rel : rels) {
                    const QString p = dir + QLatin1Char('/') + rel;
                    if (QFileInfo::exists(p)) hits << p;
                }
                // 最多再看一层子目录（例如 Acrobat DC\Acrobat\Acrobat.exe）
                QDir d(dir);
                for (const QString& sub2 :
                     d.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    const QString p = dir + QLatin1Char('/') + sub2 +
                                      QLatin1Char('/') + exeName;
                    if (QFileInfo::exists(p)) hits << p;
                }
            }
        }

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
                const QString p3 = dir.absolutePath() + QLatin1Char('/') + sub +
                                   QStringLiteral("/Support Files/Contents/Windows/") + exeName;
                if (QFileInfo::exists(p3)) hits << p3;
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

QString YearFromPath(const QString& path) {
    const QString norm = QDir::fromNativeSeparators(path);
    for (const QString& part : norm.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        for (int i = 0; i + 4 <= part.size(); ++i) {
            if (part.at(i) != QLatin1Char('2') || part.at(i + 1) != QLatin1Char('0')) continue;
            bool allDigits = true;
            for (int j = 0; j < 4; ++j) {
                if (!part.at(i + j).isDigit()) { allDigits = false; break; }
            }
            if (allDigits) return part.mid(i, 4);
        }
    }
    return QString();
}

QString DisplayNameFor(const QString& exePath) {
    const QFileInfo fi(exePath);
    QString base = fi.completeBaseName();  // Photoshop / Aseprite
    // 目录里带年份的（Adobe Photoshop 2024）用路径里的年份补充
    const QString year = YearFromPath(exePath);
    if (!year.isEmpty() && !base.contains(year)) base += QLatin1Char(' ') + year;
    return base;
}

int SourceRank(const QString& source) {
    if (source == QStringLiteral("override")) return 0;
    if (source == QStringLiteral("app_paths")) return 1;
    return 2;
}

// settings.ini 的 open/<ext> 覆盖
QString OverrideKey(const QString& ext) {
    QString e = ext;
    if (e.startsWith(QLatin1Char('.'))) e = e.mid(1);
    return QStringLiteral("open/") + e.toLower();
}

// 设置页（或 MCP list_editors）扫描后留下的候选，放在配置目录的 editors.json。
// 打开图片的路径只读这份缓存，不做任何目录扫描。
QString EditorCachePath() {
    return QFileInfo(cfg::Config::IniPath()).absolutePath() +
           QStringLiteral("/editors.json");
}

QJsonObject g_editorCache;
bool g_cacheLoaded = false;

void EnsureEditorCacheLoaded() {
    if (g_cacheLoaded) return;
    g_cacheLoaded = true;
    QFile f(EditorCachePath());
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) return;
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt() == 1 &&
        root.value(QStringLiteral("exts")).isObject()) {
        g_editorCache = root.value(QStringLiteral("exts")).toObject();
    }
}

void SaveEditorCacheFile() {
    const QString path = EditorCachePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("exts"), g_editorCache);
    QFile f(path + QStringLiteral(".tmp"));
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    f.close();
    QFile::remove(path);
    QFile::rename(path + QStringLiteral(".tmp"), path);
}

void StoreEditorCache(const QString& ext, const QVector<EditorCandidate>& cands) {
    EnsureEditorCacheLoaded();
    QJsonArray arr;
    for (const EditorCandidate& c : cands) {
        if (c.source == QStringLiteral("override") || !c.exists) continue;
        arr.append(QJsonObject{{QStringLiteral("exe_path"), c.exePath},
                               {QStringLiteral("display_name"), c.displayName},
                               {QStringLiteral("version"), c.version},
                               {QStringLiteral("source"), c.source}});
    }
    g_editorCache.insert(ext, arr);
    SaveEditorCacheFile();
}

QVector<EditorCandidate> CachedCandidates(const QString& ext) {
    EnsureEditorCacheLoaded();
    QVector<EditorCandidate> out;
    const QJsonArray arr = g_editorCache.value(ext).toArray();
    for (const QJsonValue& v : arr) {
        const QJsonObject o = v.toObject();
        EditorCandidate c;
        c.exePath = o.value(QStringLiteral("exe_path")).toString();
        if (c.exePath.isEmpty() || !QFileInfo::exists(c.exePath)) continue;
        c.displayName = o.value(QStringLiteral("display_name")).toString();
        c.version = o.value(QStringLiteral("version")).toString();
        c.source = o.value(QStringLiteral("source")).toString();
        c.exists = true;
        out.push_back(c);
    }
    if (!out.isEmpty()) out.first().recommended = true;
    return out;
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

QVector<EditorCandidate> CandidatesDetailed(const QString& ext) {
    QVector<EditorCandidate> out;
    const FormatRule* rule = RuleFor(ext);
    if (!rule) return out;

    auto canonicalKey = [](const QString& p) {
        const QString canon = QFileInfo(p).canonicalFilePath();
        return (canon.isEmpty() ? QDir::cleanPath(p) : canon).toLower();
    };
    auto add = [&out, &canonicalKey](const QString& p, const QString& source) {
        if (p.isEmpty() || !QFileInfo::exists(p)) return;
        const QString key = canonicalKey(p);
        for (auto& c : out) {
            if (canonicalKey(c.exePath) == key) {
                // 同一个程序可能同时被注册表和目录扫描命中，保留更权威的来源
                if (SourceRank(source) < SourceRank(c.source)) c.source = source;
                return;
            }
        }
        EditorCandidate c;
        c.exePath = QDir::toNativeSeparators(p);
        c.displayName = DisplayNameFor(p);
        c.version = YearFromPath(p);
        c.source = source;
        c.exists = true;
        out.push_back(c);
    };

    // 用户覆盖永远是第一优先
    add(UserOverride(ext), QStringLiteral("override"));
    add(FromAppPaths(QString::fromLatin1(rule->primary)), QStringLiteral("app_paths"));
    if (rule->secondary[0]) {
        add(FromAppPaths(QString::fromLatin1(rule->secondary)), QStringLiteral("app_paths"));
    }
    for (const QString& p : KnownLocations(QString::fromLatin1(rule->primary))) {
        add(p, QStringLiteral("scan"));
    }
    if (rule->secondary[0]) {
        for (const QString& p : KnownLocations(QString::fromLatin1(rule->secondary))) {
            add(p, QStringLiteral("scan"));
        }
    }

    // 多版本共存：年份新的在前，同年份时 App Paths 在目录扫描之前
    std::stable_sort(out.begin(), out.end(),
                     [](const EditorCandidate& a, const EditorCandidate& b) {
                         const bool ao = a.source == QStringLiteral("override");
                         const bool bo = b.source == QStringLiteral("override");
                         if (ao != bo) return ao;
                         const int va = a.version.toInt();
                         const int vb = b.version.toInt();
                         if (va != vb) return va > vb;
                         return SourceRank(a.source) < SourceRank(b.source);
                     });
    if (!out.isEmpty()) out.first().recommended = true;
    StoreEditorCache(ext, out);
    return out;
}

Editor Find(const QString& ext) {
    Editor e;
    if (!RuleFor(ext)) return e;
    const QVector<EditorCandidate> cands = CandidatesDetailed(ext);
    if (cands.isEmpty()) return e;
    const EditorCandidate& c = cands.first();
    e.exePath = c.exePath;
    e.displayName = c.displayName;
    e.fromUser = c.source == QStringLiteral("override");
    if (e.fromUser) e.displayName += QStringLiteral(" · 手动指定");
    return e;
}

Editor FindFast(const QString& ext) {
    Editor e;
    const FormatRule* rule = RuleFor(ext);
    if (!rule) return e;

    // 1) 用户在设置里手动指定的程序
    const QString user = UserOverride(ext);
    if (!user.isEmpty() && QFileInfo::exists(user)) {
        e.exePath = QDir::toNativeSeparators(user);
        e.displayName = DisplayNameFor(user) + QStringLiteral(" · 手动指定");
        e.fromUser = true;
        return e;
    }

    // 2) 设置页 / MCP 上次扫描后留下的候选（不扫盘）
    const QVector<EditorCandidate> cached = CachedCandidates(ext);
    if (!cached.isEmpty()) {
        const EditorCandidate& c = cached.first();
        e.exePath = c.exePath;
        e.displayName = c.displayName;
        return e;
    }

    // 3) 兜底只看 App Paths 注册表，同样不扫盘
    QString hit = FromAppPaths(QString::fromLatin1(rule->primary));
    if (hit.isEmpty() && rule->secondary[0]) {
        hit = FromAppPaths(QString::fromLatin1(rule->secondary));
    }
    if (!hit.isEmpty()) {
        e.exePath = hit;
        e.displayName = DisplayNameFor(hit);
    }
    return e;
}

QStringList Candidates(const QString& ext) {
    QStringList out;
    for (const EditorCandidate& c : CandidatesDetailed(ext)) out << c.exePath;
    return out;
}

bool Launch(const QString& ext, const QString& filePath, QString* err) {
    if (!QFileInfo::exists(filePath)) {
        if (err) *err = QStringLiteral("文件不存在");
        return false;
    }
    Editor e = FindFast(ext);
    if (e.exePath.isEmpty()) e = Find(ext);  // 用户点「用编辑器打开」时允许扫一次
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
