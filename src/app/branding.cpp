// branding.cpp — branding.ini 读取与回退
//
// 优先级：branding.ini（exe 旁，可选）> version.h 编译值。
// 键存在且非空才覆盖；整段缺失、文件缺失都算正常（分发者可删），
// 只有「文件存在但 QSettings 解析报错」才升 WARN。
#include "branding.h"

#include "log.h"
#include "v233/version.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QSettings>

namespace v233 {
namespace branding {
namespace {

Info g_info;
bool g_loaded = false;

QString Trimmed(const QSettings& s, const QString& key) {
    return s.value(key).toString().trimmed();
}

// 键存在且非空 → 覆盖；返回是否发生了覆盖
bool Apply(QSettings& s, const QString& key, QString& target) {
    if (!s.contains(key)) return false;
    const QString v = Trimmed(s, key);
    if (v.isEmpty()) return false;
    target = v;
    return true;
}

}  // namespace

const Info& Get() {
    if (g_loaded) return g_info;
    g_loaded = true;

    // 编译默认（version.h 由 CMake configure_file 生成）
    g_info.productName = QStringLiteral(V233_PRODUCT_NAME);
    g_info.author      = QStringLiteral(V233_AUTHOR);
    g_info.copyright   = QString::fromUtf8(V233_COPYRIGHT);
    g_info.releasesUrl = QStringLiteral("https://github.com/mizu-kara/233view/releases/latest");
    g_info.updateChannel = QStringLiteral("stable");

    const QString path =
        QCoreApplication::applicationDirPath() + QStringLiteral("/branding.ini");
    if (!QFileInfo::exists(path)) return g_info;  // 缺文件是常态，不算异常

    QSettings s(path, QSettings::IniFormat);
    s.setFallbacksEnabled(false);
    if (s.status() != QSettings::NoError) {
        log::Warn(QStringLiteral("branding"),
                  QStringLiteral("branding.ini 解析失败（status=%1），全部使用编译默认值")
                      .arg(int(s.status())));
        return g_info;
    }

    QStringList overridden;
    if (Apply(s, QStringLiteral("about/product_name"), g_info.productName))
        overridden << QStringLiteral("product_name");
    if (Apply(s, QStringLiteral("about/author"), g_info.author))
        overridden << QStringLiteral("author");
    if (Apply(s, QStringLiteral("about/email"), g_info.email))
        overridden << QStringLiteral("email");
    if (Apply(s, QStringLiteral("about/releases_url"), g_info.releasesUrl))
        overridden << QStringLiteral("releases_url");
    if (Apply(s, QStringLiteral("about/copyright"), g_info.copyright))
        overridden << QStringLiteral("copyright");
    if (Apply(s, QStringLiteral("about/license_line"), g_info.licenseLine))
        overridden << QStringLiteral("license_line");
    if (Apply(s, QStringLiteral("about/homepage"), g_info.homepage))
        overridden << QStringLiteral("homepage");
    if (Apply(s, QStringLiteral("about/feedback"), g_info.feedback))
        overridden << QStringLiteral("feedback");
    if (Apply(s, QStringLiteral("about/footnote"), g_info.footnote))
        overridden << QStringLiteral("footnote");
    if (Apply(s, QStringLiteral("update/url"), g_info.updateUrl))
        overridden << QStringLiteral("update.url");
    if (Apply(s, QStringLiteral("update/channel"), g_info.updateChannel))
        overridden << QStringLiteral("update.channel");
    if (Apply(s, QStringLiteral("wiki/base_url"), g_info.wikiBaseUrl))
        overridden << QStringLiteral("wiki.base_url");

    if (!overridden.isEmpty()) {
        log::Info(QStringLiteral("branding"),
                  QStringLiteral("branding.ini 已生效: %1").arg(overridden.join(QStringLiteral(", "))));
    }
    return g_info;
}

}  // namespace branding
}  // namespace v233
