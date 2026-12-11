// default_app.h — 「设为默认」与缩略图扩展注册
//
// Windows 8 起不允许程序自行修改默认程序（SetDefault 被系统拦死），所以这里只做三件事：
//   1. 检测：.png/.jpg/.jpeg/.webp 的 UserChoice 指向谁、9 种格式各自的打开方式
//   2. 注册：写 233VIEW.Image / Applications\233View.exe / Capabilities / RegisteredApplications
//      （全部在 HKCU，零 UAC，对照 tools/register-thumb.ps1 与 docs/04 §9.2）
//   3. 跳转：打开系统「默认应用」页并尽量定位到 233VIEW
#pragma once

#include <QString>
#include <QVector>

namespace v233 {
namespace deflt {

enum class AppState {
    Ours,   // 233VIEW
    Other,  // 别的程序（Photoshop / 照片 …）
    None,   // 没设置
};

struct FormatStatus {
    QString ext;      // ".psd"（带点，原样显示）
    QString appName;  // "233VIEW" / "Photoshop" / 空
    AppState state = AppState::None;
};

// 默认程序页的四态
enum class DefaultState {
    IsDefault,      // 四种图片格式全是 233VIEW
    Partial,        // 只有一部分
    NotDefault,     // 全都不是
    NotRegistered,  // 当前 exe 没注册到系统（绿色版直接跑）
};

DefaultState ProbeDefaultState(QString* currentAppName);
QVector<FormatStatus> ProbeFormats();

bool RegisteredWithWindows();
bool RegisterAsHandler();   // 四项注册；返回是否全部成功
void OpenDefaultAppsSettings();

// 缩略图扩展（HKCU，零 UAC）
bool ThumbnailRegistered();
bool RegisterThumbnail();
bool UnregisterThumbnail();
void NotifyShellAssocChanged();

// 注册表小工具（供「恢复原值」类操作复用）
QString Clsid_233Thumb();

}  // namespace deflt
}  // namespace v233
