#include "updater.h"
#include "i18n.h"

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
    Checker checker;
    int rejected = 0;
    QObject::connect(&checker, &Checker::failed, [&](const QString&) { ++rejected; });
    checker.check(QString());
    checker.check("http://example.invalid/manifest.json");
    CHECK(rejected == 2);
    return 0;
}
