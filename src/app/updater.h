// updater.h — 软件内更新（V1.2）
//
// 流程：拉 manifest -> 比对版本 -> 下载安装包 -> 校验 sha256 -> 启动安装包。
// 更新流程见 docs/13 §3。
//
// 硬约束：
//   1. 只有用户点「检查更新」才发起网络请求（默认完全离线）
//   2. 固定 LightAH 分支及安装包，拒绝跨渠道或重定向
//   3. 下载完必须过 sha256 才允许执行；不匹配直接删掉并报错
//   4. 只启动安装包，不自己覆盖任何文件
#pragma once

#include <QObject>
#include <QString>

namespace v233 {
namespace updater {

struct ReleaseInfo {
    QString version;
    QString url;      // 已解析成绝对 URL
    QString sha256;   // 小写十六进制
    QString notes;
    bool valid() const { return !version.isEmpty() && !url.isEmpty(); }
};

QString ManifestUrl();
QString InstallerUrl();
bool ParseManifest(const QByteArray& data, ReleaseInfo& info);
QString CurrentVersion();
bool IsNewer(const QString& remote, const QString& local);
QString VersionMessage(const QString& remote, const QString& local);

// 检查更新：异步，结果走信号
class Checker : public QObject {
    Q_OBJECT
public:
    explicit Checker(QObject* parent = nullptr);
    void check(const QString& manifestUrl);
signals:
    void updateAvailable(const v233::updater::ReleaseInfo& info);
    void upToDate(const QString& remoteVersion);
    void failed(const QString& message);
};

// 下载安装包：异步，成功后才回调
class Downloader : public QObject {
    Q_OBJECT
public:
    explicit Downloader(QObject* parent = nullptr);
    void start(const ReleaseInfo& info);
signals:
    void progress(qint64 received, qint64 total);
    void finished(const QString& localPath);  // 校验通过才会发出
    void failed(const QString& message);
};

// 启动安装包（静默覆盖安装，用户级零 UAC）
bool RunInstaller(const QString& setupPath, QString* err = nullptr);

}  // namespace updater
}  // namespace v233
