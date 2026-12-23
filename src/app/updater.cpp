// updater.cpp — 更新检查、下载与安装交接
#include "updater.h"

#include <QCryptographicHash>
#include <QDir>
#include <QSaveFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QVersionNumber>

#include "log.h"
#include "i18n.h"
#include "v233/version.h"

namespace v233 {
namespace updater {
namespace {

QNetworkRequest MakeRequest(const QUrl& url) {
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("233VIEW/%1").arg(QStringLiteral(V233_VERSION_STRING)));
    // 更新请求不携带任何本机信息（无机器指纹、无版本上报之外的内容）
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(30000);
    return req;
}

}  // namespace

QString ManifestUrl() {
    return QStringLiteral("https://raw.githubusercontent.com/mizu-kara/233view/refs/heads/LightAH%E7%89%88%E6%9C%AC/LightAH/manifest.json");
}

QString InstallerUrl() {
    return ManifestUrl().section(QLatin1Char('/'), 0, -2) +
           QStringLiteral("/233View-LightAH-x64-setup.exe");
}

bool ParseManifest(const QByteArray& data, ReleaseInfo& info) {
    info = {};
    const auto object = QJsonDocument::fromJson(data).object();
    const auto version = object.value(QStringLiteral("version")).toString();
    const auto hash = object.value(QStringLiteral("sha256")).toString().toLower();
    static const QRegularExpression versionPattern(QStringLiteral(R"(\A[0-9]{1,5}(?:\.[0-9]{1,5}){3}\z)"));
    static const QRegularExpression hashPattern(QStringLiteral(R"(\A[a-f0-9]{64}\z)"));
    if (object.value(QStringLiteral("channel")).toString() != QStringLiteral("LightAH") ||
        object.value(QStringLiteral("url")).toString() != InstallerUrl() ||
        !versionPattern.match(version).hasMatch() || !hashPattern.match(hash).hasMatch())
        return false;
    info = {version, InstallerUrl(), hash, object.value(QStringLiteral("notes")).toString()};
    return true;
}

QString CurrentVersion() { return QStringLiteral(V233_VERSION_STRING); }

bool IsNewer(const QString& remote, const QString& local) {
    return QVersionNumber::compare(QVersionNumber::fromString(remote).normalized(),
                                   QVersionNumber::fromString(local).normalized()) > 0;
}

QString VersionMessage(const QString& remote, const QString& local) {
    return i18n::T(IsNewer(remote, local) ? "UP-3" : "UP-2").arg(local, remote);
}

Checker::Checker(QObject* parent) : QObject(parent) {
    connect(this, &Checker::failed, this, [](const QString& message) {
        log::Warn(QStringLiteral("updater"), message);
    });
}

void Checker::check(const QString& manifestUrl) {
    if (manifestUrl != ManifestUrl()) {
        emit failed(QStringLiteral("只允许从 LightAH 分支检查更新"));
        return;
    }
    const QUrl url(ManifestUrl());

    auto* nam = new QNetworkAccessManager(this);
    auto request = MakeRequest(url);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setRawHeader("Cache-Control", "no-cache");
    QNetworkReply* reply = nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, nam] {
        reply->deleteLater();
        nam->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404)
                emit failed(QStringLiteral("LightAH 更新清单尚未发布或暂时不可用。当前版本可以继续使用。"));
            else
                emit failed(QStringLiteral("获取 LightAH 版本信息失败：%1").arg(reply->errorString()));
            return;
        }
        ReleaseInfo info;
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
            !ParseManifest(reply->readAll(), info)) {
            emit failed(QStringLiteral("LightAH 更新清单无效或渠道不匹配，已停止更新。"));
            return;
        }
        log::Info(QStringLiteral("updater"),
                  QStringLiteral("本机 %1，清单版本 %2").arg(CurrentVersion(), info.version));
        if (IsNewer(info.version, CurrentVersion())) {
            emit updateAvailable(info);
        } else {
            emit upToDate(info.version);
        }
    });
}

Downloader::Downloader(QObject* parent) : QObject(parent) {}

void Downloader::start(const ReleaseInfo& info) {
    if (info.url != InstallerUrl() || info.sha256.size() != 64) {
        emit failed(QStringLiteral("未找到可信的 LightAH 安装包，已停止下载。"));
        return;
    }
    const QUrl url(InstallerUrl());

    QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
                  QStringLiteral("/233View-LightAH-update");
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/") + QFileInfo(url.path()).fileName();

    auto* nam = new QNetworkAccessManager(this);
    QNetworkReply* reply = nam->get(MakeRequest(url));

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 got, qint64 total) { emit progress(got, total); });

    connect(reply, &QNetworkReply::finished, this, [this, reply, nam, path, info] {
        reply->deleteLater();
        nam->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(QStringLiteral("下载失败：%1").arg(reply->errorString()));
            return;
        }
        const QByteArray data = reply->readAll();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 || data.isEmpty()) {
            emit failed(QStringLiteral("下载内容为空"));
            return;
        }

        // 先算哈希，通过了才落盘——避免留下一个"看起来能装"的坏包
        const QByteArray digest =
            QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().toLower();
        if (digest != info.sha256.toLatin1()) {
            emit failed(QStringLiteral("校验失败（sha256 不匹配），已拒绝安装。\n期望 %1\n实际 %2")
                            .arg(info.sha256, QString::fromLatin1(digest)));
            return;
        }

        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) {
            emit failed(QStringLiteral("无法写入临时文件：%1").arg(path));
            return;
        }
        if (f.write(data) != data.size() || !f.commit()) {
            emit failed(QStringLiteral("无法保存安装包：%1").arg(f.errorString()));
            return;
        }
        log::Info(QStringLiteral("updater"),
                  QStringLiteral("下载完成并校验通过：%1").arg(path));
        emit finished(path);
    });
}

bool RunInstaller(const QString& setupPath, QString* err) {
    if (!QFileInfo::exists(setupPath)) {
        if (err) *err = QStringLiteral("安装包不存在");
        return false;
    }
    // 静默覆盖安装：Inno 会自己退出旧进程提示 / 保留用户配置
    const bool ok = QProcess::startDetached(setupPath, {QStringLiteral("/SILENT"),
                                                        QStringLiteral("/SUPPRESSMSGBOXES"),
                                                        QStringLiteral("/NORESTART")});
    if (!ok && err) *err = QStringLiteral("无法启动安装包");
    return ok;
}

}  // namespace updater
}  // namespace v233
