#include "cache_store.h"
#include "mcp_control.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

#include "settings_data.h"

namespace v233 {
namespace mcpctl {
namespace {

QSettings Ini() {
    return QSettings(cfg::Config::IniPath(), QSettings::IniFormat);
}

QString HistoryPath() {
    return QFileInfo(cfg::Config::IniPath()).absolutePath() +
           QStringLiteral("/mcp-history.json");
}

struct KeySpec {
    const char* key;
    const char* ini;
    const char* def;
};
constexpr KeySpec kKeys[] = {
    {"theme", "appearance/theme", "follow"},
    {"language", "ui/language", "follow"},
    {"cache_cap_mb", "cache/auto_clean_mb", "512"},
};

const KeySpec* SpecFor(const QString& key) {
    for (const auto& k : kKeys) {
        if (key == QString::fromLatin1(k.key)) return &k;
    }
    return nullptr;
}

QJsonArray HistoryToJson(const QVector<HistoryEntry>& entries) {
    QJsonArray arr;
    for (const HistoryEntry& e : entries) {
        QJsonArray changes;
        for (const Change& c : e.changes) {
            changes.append(QJsonObject{{QStringLiteral("key"), c.key},
                                       {QStringLiteral("before"), c.before},
                                       {QStringLiteral("after"), c.after}});
        }
        arr.append(QJsonObject{{QStringLiteral("time"), e.time},
                               {QStringLiteral("tool"), e.tool},
                               {QStringLiteral("summary"), e.summary},
                               {QStringLiteral("changes"), changes}});
    }
    return arr;
}

QVector<HistoryEntry> LoadHistory() {
    QVector<HistoryEntry> out;
    QFile f(HistoryPath());
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isArray()) return out;
    for (const QJsonValue& v : doc.array()) {
        const QJsonObject o = v.toObject();
        HistoryEntry e;
        e.time = o.value(QStringLiteral("time")).toString();
        e.tool = o.value(QStringLiteral("tool")).toString();
        e.summary = o.value(QStringLiteral("summary")).toString();
        for (const QJsonValue& cv : o.value(QStringLiteral("changes")).toArray()) {
            const QJsonObject co = cv.toObject();
            e.changes.push_back({co.value(QStringLiteral("key")).toString(),
                                 co.value(QStringLiteral("before")).toString(),
                                 co.value(QStringLiteral("after")).toString()});
        }
        out.push_back(e);
    }
    return out;
}

void SaveHistory(const QVector<HistoryEntry>& entries) {
    const QString path = HistoryPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString tmp = path + QStringLiteral(".tmp");
    {
        QFile f(tmp);
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write(QJsonDocument(HistoryToJson(entries)).toJson(QJsonDocument::Indented));
        f.close();
    }
    QFile::remove(path);
    QFile::rename(tmp, path);
}

void ApplyRaw(const QString& iniKey, const QString& value) {
    QSettings s = Ini();
    if (value.isEmpty()) {
        s.remove(iniKey);
    } else {
        s.setValue(iniKey, value);
    }
    s.sync();
    if (iniKey == QStringLiteral("cache/auto_clean_mb")) {
        cache::Schedule(value.isEmpty() ? 512 : value.toInt());
    }
}

bool JsonMentionsMcp(const QJsonValue& v) {
    if (v.isString()) {
        return v.toString().contains(QStringLiteral("233view.mcp"), Qt::CaseInsensitive) ||
               v.toString().contains(QStringLiteral("233view mcp"), Qt::CaseInsensitive);
    }
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (JsonMentionsMcp(it.value())) return true;
        }
    }
    if (v.isArray()) {
        for (const QJsonValue& item : v.toArray()) {
            if (JsonMentionsMcp(item)) return true;
        }
    }
    return false;
}

bool ConfigMentionsMcp(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray bytes = f.readAll();
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError) {
        // 配置可能带注释或格式不标准：退到按关键字粗查
        return bytes.toLower().contains("233view.mcp");
    }
    if (doc.isObject()) return JsonMentionsMcp(doc.object());
    if (doc.isArray()) return JsonMentionsMcp(doc.array());
    return false;
}

}  // namespace

bool Enabled() {
    return Ini().value(QStringLiteral("mcp/enabled"), true).toBool();
}

void SetEnabled(bool on) {
    QSettings s = Ini();
    s.setValue(QStringLiteral("mcp/enabled"), on);
    s.sync();
}

bool AllowWrite() {
    return Ini().value(QStringLiteral("mcp/allow_write"), true).toBool();
}

void SetAllowWrite(bool on) {
    QSettings s = Ini();
    s.setValue(QStringLiteral("mcp/allow_write"), on);
    s.sync();
}

bool IsWritableKey(const QString& key) {
    return SpecFor(key) != nullptr;
}

QString IniKeyFor(const QString& key) {
    const KeySpec* spec = SpecFor(key);
    return spec ? QString::fromLatin1(spec->ini) : QString();
}

QStringList WritableKeys() {
    QStringList out;
    for (const auto& k : kKeys) out << QString::fromLatin1(k.key);
    return out;
}

bool ValidateSetting(const QString& key, const QString& value, QString* allowed) {
    QStringList ok;
    bool valid = false;
    if (key == QStringLiteral("theme")) {
        ok = {QStringLiteral("follow"), QStringLiteral("dark"), QStringLiteral("light"),
              QStringLiteral("pink")};
        valid = ok.contains(value);
    } else if (key == QStringLiteral("language")) {
        ok = {QStringLiteral("follow"), QStringLiteral("zh-Hans"), QStringLiteral("zh-Hant"),
              QStringLiteral("ja"), QStringLiteral("en"), QStringLiteral("it")};
        valid = ok.contains(value);
    } else if (key == QStringLiteral("cache_cap_mb")) {
        ok = {QStringLiteral("0"), QStringLiteral("256"), QStringLiteral("512"),
              QStringLiteral("1024"), QStringLiteral("2048")};
        valid = ok.contains(value);
    }
    if (allowed) *allowed = ok.join(QStringLiteral(", "));
    return valid;
}

QString ReadSetting(const QString& key, bool* ok) {
    const KeySpec* spec = SpecFor(key);
    if (!spec) {
        if (ok) *ok = false;
        return QString();
    }
    if (ok) *ok = true;
    return Ini().value(QString::fromLatin1(spec->ini), QString::fromLatin1(spec->def)).toString();
}

bool WriteSetting(const QString& key, const QString& value, QString* err) {
    const KeySpec* spec = SpecFor(key);
    if (!spec) {
        if (err) *err = QStringLiteral("setting_not_writable");
        return false;
    }
    QString allowed;
    if (!ValidateSetting(key, value, &allowed)) {
        if (err) *err = QStringLiteral("invalid_value: %1").arg(allowed);
        return false;
    }
    ApplyRaw(QString::fromLatin1(spec->ini), value);
    return true;
}

QString OpenWithKey(const QString& ext) {
    QString e = ext;
    if (e.startsWith(QLatin1Char('.'))) e = e.mid(1);
    return QStringLiteral("open/") + e.toLower();
}

int Revision() {
    return Ini().value(QStringLiteral("mcp/revision"), 0).toInt();
}

int BumpRevision() {
    QSettings s = Ini();
    const int next = s.value(QStringLiteral("mcp/revision"), 0).toInt() + 1;
    s.setValue(QStringLiteral("mcp/revision"), next);
    s.sync();
    return next;
}

QVector<HistoryEntry> History() {
    return LoadHistory();
}

void RecordHistory(const HistoryEntry& entry) {
    QVector<HistoryEntry> entries = LoadHistory();
    entries.push_back(entry);
    while (entries.size() > 20) entries.removeFirst();
    SaveHistory(entries);
}

bool UndoLast(QString* summary, QString* err) {
    QVector<HistoryEntry> entries = LoadHistory();
    if (entries.isEmpty()) {
        if (err) *err = QStringLiteral("undo_empty");
        return false;
    }
    const HistoryEntry last = entries.takeLast();
    for (const Change& c : last.changes) {
        ApplyRaw(c.key, c.before);
    }
    SaveHistory(entries);
    BumpRevision();
    if (summary) *summary = last.summary;
    return true;
}

QString McpExePath() {
    return QDir::toNativeSeparators(QCoreApplication::applicationDirPath() +
                                    QStringLiteral("/233View.Mcp.exe"));
}

QStringList ConfiguredClients() {
    QStringList out;
    const QString appData = qEnvironmentVariable("APPDATA");
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    const QString claude = appData + QStringLiteral("/Claude/claude_desktop_config.json");
    const QString cursor = home + QStringLiteral("/.cursor/mcp.json");
    if (ConfigMentionsMcp(claude)) out << QStringLiteral("Claude Desktop");
    if (ConfigMentionsMcp(cursor)) out << QStringLiteral("Cursor");
    return out;
}

}  // namespace mcpctl
}  // namespace v233
