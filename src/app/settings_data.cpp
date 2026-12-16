#include "settings_data.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

#include "log.h"

namespace v233 {
namespace cfg {
namespace {

Config g_config;

QString ConfigDir() {
    // %APPDATA%\233View —— 用 GenericConfigLocation 再拼一级，
    // 避免 AppConfigLocation 带上 organization/app 两层导致 %APPDATA%\233View\233View
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
    return base + QStringLiteral("/233View");
}

void EnsureDir(const QString& dir) {
    QDir d;
    if (!d.exists(dir)) d.mkpath(dir);
}

// 把 QSettings 读成 "有多少个非空键"，用来判断配置文件是否可用
int NonEmptyKeys(QSettings& s) {
    int n = 0;
    for (const QString& k : s.childKeys()) {
        if (!s.value(k).toString().isEmpty()) ++n;
    }
    for (const QString& g : s.childGroups()) {
        s.beginGroup(g);
        for (const QString& k : s.childKeys()) {
            if (!s.value(k).toString().isEmpty()) ++n;
        }
        s.endGroup();
    }
    return n;
}

}  // namespace

Config& Config::Get() { return g_config; }
const Config& Config::Peek() { return g_config; }

QString Config::IniPath() { return ConfigDir() + QStringLiteral("/settings.ini"); }
QString Config::CacheDir() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    return (base.isEmpty() ? QDir::homePath() + QStringLiteral("/.cache") : base) +
           QStringLiteral("/233View");
}
// 委托给 log::Dir()：日志写哪里，设置页就显示/打开哪里。
// 曾经这边自己用 QStandardPaths 算、那边用环境变量算，来源分叉过。
QString Config::LogDir() { return v233::log::Dir(); }

QString Config::LangCode(Lang v) {
    switch (v) {
        case Lang::ZhHans: return QStringLiteral("zh-Hans");
        case Lang::ZhHant: return QStringLiteral("zh-Hant");
        case Lang::Ja: return QStringLiteral("ja");
        case Lang::En: return QStringLiteral("en");
        case Lang::It: return QStringLiteral("it");
        case Lang::Follow:
        default: return QStringLiteral("follow");
    }
}

Lang Config::LangFromCode(const QString& code) {
    if (code == QStringLiteral("zh-Hans")) return Lang::ZhHans;
    if (code == QStringLiteral("zh-Hant")) return Lang::ZhHant;
    if (code == QStringLiteral("ja")) return Lang::Ja;
    if (code == QStringLiteral("en")) return Lang::En;
    if (code == QStringLiteral("it")) return Lang::It;
    return Lang::Follow;
}

QString Config::ScaleValue(Scale v) {
    switch (v) {
        case Scale::S100: return QStringLiteral("100");
        case Scale::S125: return QStringLiteral("125");
        case Scale::S150: return QStringLiteral("150");
        case Scale::Follow:
        default: return QStringLiteral("follow");
    }
}

Scale Config::ScaleFromValue(const QString& value) {
    if (value == QStringLiteral("100")) return Scale::S100;
    if (value == QStringLiteral("125")) return Scale::S125;
    if (value == QStringLiteral("150")) return Scale::S150;
    return Scale::Follow;
}

QString Config::PeekScaleFactor() {
    QSettings s(IniPath(), QSettings::IniFormat);
    const QString v = s.value(QStringLiteral("appearance/ui_scale")).toString();
    // 只有固定倍率才需要 QT_SCALE_FACTOR；follow 交给系统的 DPI 设置
    if (v == QStringLiteral("100") || v == QStringLiteral("125") ||
        v == QStringLiteral("150")) {
        return v;
    }
    return QString();
}

void Config::Load() {
    EnsureDir(ConfigDir());

    const QString primary = IniPath();
    const QString backup = primary + QStringLiteral(".bak");

    // 主文件损坏（0 键）但 .bak 有内容 → 用备份（docs/07 §5.3 第 3 条）
    QString source = primary;
    {
        QSettings probe(primary, QSettings::IniFormat);
        if (NonEmptyKeys(probe) == 0 && QFileInfo::exists(backup)) {
            QSettings probeBak(backup, QSettings::IniFormat);
            if (NonEmptyKeys(probeBak) > 0) {
                v233::log::Warn(QStringLiteral("config/fallback"),
                                QStringLiteral("settings.ini 为空，改用 .bak"));
                source = backup;
            }
        }
    }

    QSettings s(source, QSettings::IniFormat);
    const int keys = NonEmptyKeys(s);
    if (keys == 0) {
        v233::log::Info(QStringLiteral("config/default"), QStringLiteral("使用默认设置"));
    }

    Config loaded;
    loaded.lang = LangFromCode(s.value(QStringLiteral("ui/language"), QStringLiteral("follow")).toString());
    loaded.lastPage = s.value(QStringLiteral("ui/last_page"), 0).toInt();
    const int w = s.value(QStringLiteral("ui/window_w"), 0).toInt();
    const int h = s.value(QStringLiteral("ui/window_h"), 0).toInt();
    loaded.windowSize = (w > 0 && h > 0) ? QSize(w, h) : QSize(0, 0);

    const QString themeValue =
        s.value(QStringLiteral("appearance/theme"), QStringLiteral("follow")).toString();
    loaded.theme = themeValue == QStringLiteral("dark")    ? ThemeMode::Dark
                   : themeValue == QStringLiteral("light") ? ThemeMode::Light
                   : themeValue == QStringLiteral("pink")  ? ThemeMode::Pink
                                                           : ThemeMode::Follow;
    loaded.scale = ScaleFromValue(s.value(QStringLiteral("appearance/ui_scale"),
                                          QStringLiteral("follow")).toString());

    loaded.cacheCapMb = s.value(QStringLiteral("cache/auto_clean_mb"), 512).toInt();
    if (loaded.cacheCapMb < 0) loaded.cacheCapMb = 512;

    g_config = loaded;
}

void Config::Save() const {
    EnsureDir(ConfigDir());

    const QString primary = IniPath();
    const QString tmp = primary + QStringLiteral(".tmp");

    // 1. 备份现有文件（只留一份）
    if (QFileInfo::exists(primary)) {
        QFile::remove(primary + QStringLiteral(".bak"));
        QFile::copy(primary, primary + QStringLiteral(".bak"));
    }

    // 2. 写 tmp 并 flush
    {
        QSettings out(tmp, QSettings::IniFormat);
        // 保留本类不认识的键（open/<ext>、mcp/* 等）：AI / 打开方式页会写这些键，
        // 旧实现会整文件重写并把它们抹掉。
        static const QSet<QString> managed = {
            QStringLiteral("general/schema_version"), QStringLiteral("ui/language"),
            QStringLiteral("ui/last_page"), QStringLiteral("ui/window_w"),
            QStringLiteral("ui/window_h"), QStringLiteral("appearance/theme"),
            QStringLiteral("appearance/ui_scale"), QStringLiteral("cache/auto_clean_mb")};
        QSettings existing(primary, QSettings::IniFormat);
        for (const QString& key : existing.allKeys()) {
            if (!managed.contains(key)) out.setValue(key, existing.value(key));
        }
        out.setValue(QStringLiteral("general/schema_version"), 1);
        out.setValue(QStringLiteral("ui/language"), LangCode(lang));
        out.setValue(QStringLiteral("ui/last_page"), lastPage);
        if (windowSize.isValid()) {
            out.setValue(QStringLiteral("ui/window_w"), windowSize.width());
            out.setValue(QStringLiteral("ui/window_h"), windowSize.height());
        }
        out.setValue(QStringLiteral("appearance/theme"),
                     theme == ThemeMode::Dark    ? QStringLiteral("dark")
                     : theme == ThemeMode::Light ? QStringLiteral("light")
                     : theme == ThemeMode::Pink  ? QStringLiteral("pink")
                                                 : QStringLiteral("follow"));
        out.setValue(QStringLiteral("appearance/ui_scale"), ScaleValue(scale));
        out.setValue(QStringLiteral("cache/auto_clean_mb"), cacheCapMb);
        out.sync();
    }

    // 3. rename 覆盖（QFile::rename 在同卷上是原子的）
    QFile::remove(primary);
    if (!QFile::rename(tmp, primary)) {
        v233::log::Warn(QStringLiteral("config/save_failed"), tmp);
    }
}

}  // namespace cfg
}  // namespace v233
