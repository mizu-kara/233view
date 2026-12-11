#include "i18n.h"

#include <QHash>
#include <QLocale>

namespace v233 {
namespace i18n {
namespace {

struct Row {
    const char* id;
    const char* zh;
    const char* zhHant;
    const char* ja;
    const char* en;
    const char* it;
};

#include "i18n_table.inc"

const QHash<QByteArray, const Row*>& ById() {
    static const QHash<QByteArray, const Row*> map = [] {
        QHash<QByteArray, const Row*> m;
        m.reserve(kRowCount);
        for (int i = 0; i < kRowCount; ++i) m.insert(QByteArray(kRows[i].id), &kRows[i]);
        return m;
    }();
    return map;
}

const QHash<QString, const Row*>& ByZh() {
    static const QHash<QString, const Row*> map = [] {
        QHash<QString, const Row*> m;
        m.reserve(kRowCount);
        for (int i = 0; i < kRowCount; ++i) {
            m.insert(QString::fromUtf8(kRows[i].zh), &kRows[i]);
        }
        return m;
    }();
    return map;
}

cfg::Lang g_lang = cfg::Lang::Follow;

QString Column(const Row* row, cfg::Lang lang) {
    switch (lang) {
        case cfg::Lang::ZhHant: return QString::fromUtf8(row->zhHant);
        case cfg::Lang::Ja: return QString::fromUtf8(row->ja);
        case cfg::Lang::En: return QString::fromUtf8(row->en);
        case cfg::Lang::It: return QString::fromUtf8(row->it);
        case cfg::Lang::ZhHans:
        case cfg::Lang::Follow:
        default: return QString::fromUtf8(row->zh);
    }
}

}  // namespace

cfg::Lang DetectSystem() {
    // uiLanguages 的第一项才是用户真正在用的语言（zh-Hant-TW / it-IT …）
    const QStringList langs = QLocale::system().uiLanguages();
    const QString tag = langs.isEmpty() ? QLocale::system().name() : langs.first();
    const QString lower = tag.toLower();
    if (lower.startsWith(QStringLiteral("zh"))) {
        if (lower.contains(QStringLiteral("hant")) || lower.contains(QStringLiteral("-tw")) ||
            lower.contains(QStringLiteral("-hk")) || lower.contains(QStringLiteral("-mo"))) {
            return cfg::Lang::ZhHant;
        }
        return cfg::Lang::ZhHans;
    }
    if (lower.startsWith(QStringLiteral("ja"))) return cfg::Lang::Ja;
    if (lower.startsWith(QStringLiteral("it"))) return cfg::Lang::It;
    if (lower.startsWith(QStringLiteral("en"))) return cfg::Lang::En;
    return cfg::Lang::En;  // 不支持的系统语言一律英文（09 §2 第 1 条）
}

cfg::Lang Current() {
    if (g_lang == cfg::Lang::Follow) return DetectSystem();
    return g_lang;
}

void Set(cfg::Lang lang) { g_lang = lang; }

QString NativeName(cfg::Lang lang) {
    switch (lang) {
        case cfg::Lang::ZhHans: return QStringLiteral("简体中文");
        case cfg::Lang::ZhHant: return QStringLiteral("繁體中文");
        case cfg::Lang::Ja: return QStringLiteral("日本語");
        case cfg::Lang::En: return QStringLiteral("English");
        case cfg::Lang::It: return QStringLiteral("Italiano");
        case cfg::Lang::Follow:
        default: return QString();
    }
}

QString T(const char* id) {
    const auto it = ById().find(QByteArray(id));
    if (it == ById().end()) return QStringLiteral("\u2039%1\u203A").arg(QString::fromUtf8(id));
    return Column(*it, Current());
}

QString S(const QString& zhHans) {
    const auto it = ByZh().find(zhHans);
    if (it == ByZh().end()) return zhHans;
    return Column(*it, Current());
}

}  // namespace i18n
}  // namespace v233
