#include "updater.h"
#include "i18n.h"
#include "branding.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QTimer>

#include <QCoreApplication>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    using namespace v233::updater;
    using v233::cfg::Lang;
    CHECK(IsNewer("2.1.8", "2.1.7"));
    CHECK(IsNewer("2.1.10", "2.1.9"));
    CHECK(!IsNewer("2.1.7", "2.1.8"));
    CHECK(!IsNewer("2.1.8", "2.1.8"));
    CHECK(!IsNewer("2.1.8.0", "2.1.8"));
    for (Lang lang : {Lang::ZhHans, Lang::ZhHant, Lang::Ja, Lang::En, Lang::It}) {
        v233::i18n::Set(lang);
        const auto newer = VersionMessage("2.1.8", "2.1.7");
        const auto same = VersionMessage("2.1.8", "2.1.8");
        const auto older = VersionMessage("2.1.7", "2.1.8");
        CHECK(newer.contains("2.1.7") && newer.contains("2.1.8"));
        CHECK(same.count("2.1.8") == 2);
        CHECK(older.contains("2.1.7") && older.contains("2.1.8"));
        CHECK(!newer.contains('[') && !newer.contains('%'));
        CHECK(!same.contains('[') && !same.contains('%'));
        if (lang == Lang::ZhHans) {
            CHECK(newer.startsWith(QStringLiteral("发现新版本 2.1.8")));
            CHECK(older.startsWith(QStringLiteral("无需更新。本机 2.1.8")));
        }
    }
    const auto& brand = v233::branding::Get();
    CHECK(brand.updateChannel == "LightAH" && brand.updateUrl == ManifestUrl());
    CHECK(brand.releasesUrl.endsWith("/tree/LightAH%E7%89%88%E6%9C%AC/LightAH"));
    CHECK(InstallerUrl().startsWith("https://raw.githubusercontent.com/mizu-kara/233view/refs/heads/LightAH%E7%89%88%E6%9C%AC/LightAH/"));
    CHECK(IsNewer("2.2.0.2", "2.2.0.1"));
    CHECK(!IsNewer("2.2.0.1", "2.2.0.2"));
    QJsonObject payload{{"version","2.2.0.2"},{"url",InstallerUrl()},
                        {"channel","LightAH"},{"sha256",QString(64, 'a')}};
    ReleaseInfo release;
    auto parse = [&](const QJsonObject& o){ return ParseManifest(QJsonDocument(o).toJson(),release); };
    CHECK(parse(payload) && release.valid());
    for (const auto& key : {"version","channel","url","sha256"}) {
        auto bad = payload;
        bad.remove(key);
        CHECK(!parse(bad) && !release.valid());
    }
    auto wrong = payload;
    wrong["channel"] = "stable";
    CHECK(!parse(wrong));
    wrong = payload;
    wrong["url"] = QString(InstallerUrl()).replace("LightAH%E7%89%88%E6%9C%AC", "main");
    CHECK(!parse(wrong));
    wrong["url"] = "https://github.com/mizu-kara/233view/releases/latest/download/setup.exe";
    CHECK(!parse(wrong));
    wrong = payload; wrong["sha256"] = QString(64,'g');
    CHECK(!parse(wrong));
    wrong = payload; wrong["version"] = "2.3.1-beta";
    CHECK(!parse(wrong));
    if (argc == 2) {
        QFile manifest(QString::fromLocal8Bit(argv[1]));
        CHECK(manifest.open(QIODevice::ReadOnly));
        CHECK(ParseManifest(manifest.readAll(), release) && release.version == CurrentVersion());
    }
    Checker checker;
    int rejected = 0;
    QObject::connect(&checker, &Checker::failed, [&](const QString&) { ++rejected; });
    checker.check(QString());
    checker.check("http://example.invalid/manifest.json");
    checker.check("https://github.com/mizu-kara/233view/releases/latest/download/manifest.json");
    CHECK(rejected == 3);
    Downloader download;
    QObject::connect(&download, &Downloader::failed, [&](const QString&) { ++rejected; });
    download.start({"9.9.9.9", "https://example.com/setup.exe", QString(64,'a'), {}});
    CHECK(rejected == 4);
    // Optional release verification. Fetch the published package, never launch it.
    if (qEnvironmentVariableIsSet("LIGHTAH_TEST_PUBLISHED")) {
        QObject::connect(&checker, &Checker::failed, [&](const QString& msg){qWarning("%s",qPrintable(msg));app.exit(2);});
        QObject::connect(&checker, &Checker::upToDate, [&](const QString& version){
            if (version != CurrentVersion() || !release.valid()) app.exit(3);
            else download.start(release);
        });
        QObject::connect(&download,&Downloader::failed,[&](const QString& msg){qWarning("%s",qPrintable(msg));app.exit(4);});
        QObject::connect(&download,&Downloader::finished,[&](const QString&){app.exit(0);});
        QTimer::singleShot(60000,&app,[&]{app.exit(5);});
        checker.check(ManifestUrl());
        return app.exec();
    }
    return 0;
}
