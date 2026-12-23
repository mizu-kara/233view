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
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(30000);
    return req;
}

}  // namespace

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
    if (manifestUrl.trimmed().isEmpty()) {
        emit failed(QStringLiteral("没有配置更新地址（branding.ini 的 update/url）"));
        return;
    }
    const QUrl url(manifestUrl.trimmed());
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
        emit failed(QStringLiteral("更新地址必须是 https"));
        return;
    }

    auto* nam = new QNetworkAccessManager(this);
    auto request = MakeRequest(url);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setRawHeader("Cache-Control", "no-cache");
    QNetworkReply* reply = nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, nam, url] {
        reply->deleteLater();
        nam->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(QStringLiteral("获取版本信息失败：%1").arg(reply->errorString()));
            return;
        }
        const QByteArray body = reply->readAll();
        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
            emit failed(QStringLiteral("版本信息格式不正确"));
            return;
        }
        const QJsonObject o = doc.object();
        ReleaseInfo info;
        info.version = o.value(QStringLiteral("version")).toString().trimmed();
        info.sha256 = o.value(QStringLiteral("sha256")).toString().trimmed().toLower();
        info.notes = o.value(QStringLiteral("notes")).toString();
        QString rawUrl = o.value(QStringLiteral("url")).toString().trimmed();
        // 相对地址相对于 manifest 位置解析（方便把 manifest 和安装包放同一目录）
        const QUrl resolved = url.resolved(QUrl(rawUrl));
        info.url = resolved.toString();

        if (rawUrl.isEmpty() || !info.valid()) {
            emit failed(QStringLiteral("版本信息缺少 version 或 url"));
            return;
        }
        qsizetype end = 0;
        if (QVersionNumber::fromString(info.version, &end).isNull() || end != info.version.size()) {
            emit failed(QStringLiteral("版本号无法比较：%1").arg(info.version));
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
    info_ = info;
    if (info.sha256.isEmpty()) {
        emit failed(QStringLiteral("版本信息缺少 sha256，拒绝下载"));
        return;
    }
    const QUrl url(info.url);
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
        emit failed(QStringLiteral("下载地址必须是 https"));
        return;
    }

    QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
                  QStringLiteral("/233View-update");
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/") + QFileInfo(url.path()).fileName();

    auto* nam = new QNetworkAccessManager(this);
    QNetworkReply* reply = nam->get(MakeRequest(url));

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 got, qint64 total) { emit progress(got, total); });

    connect(reply, &QNetworkReply::finished, this, [this, reply, nam, path] {
        reply->deleteLater();
        nam->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(QStringLiteral("下载失败：%1").arg(reply->errorString()));
            return;
        }
        const QByteArray data = reply->readAll();
        if (data.isEmpty()) {
            emit failed(QStringLiteral("下载内容为空"));
            return;
        }

        // 先算哈希，通过了才落盘——避免留下一个"看起来能装"的坏包
        const QByteArray digest =
            QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().toLower();
        if (digest != info_.sha256.toLatin1()) {
            emit failed(QStringLiteral("校验失败（sha256 不匹配），已拒绝安装。\n期望 %1\n实际 %2")
                            .arg(info_.sha256, QString::fromLatin1(digest)));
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
