// open_with.h — 用对应的编辑器打开当前文件（V1.1 M5-A）
//
// 探测三层（先便宜后贵，全程不启动任何程序）：
//   1. App Paths 注册表（HKCU / HKLM / WOW6432Node）—— 应用自己登记的权威路径
//   2. 内置候选表（Adobe / Aseprite / SAI / Blender 的常见安装目录）
//   3. 用户覆盖（settings.ini 的 open/<ext>，最高优先级）
//
// 设计要求见 docs/11 §3；「绝不主动拉起 Adobe」的修订也在这里落地：
// 只有用户显式点击（或 MCP 带 confirm:true）才启动，探测永远不启动。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace v233 {
namespace openwith {

// 一个候选编辑器
struct Editor {
    QString exePath;   // 完整路径（空 = 未找到）
    QString displayName;  // "Photoshop 2024"
    bool fromUser = false;  // 来自用户覆盖
};

// 一个候选项（同一格式可以装多个版本，例如 Photoshop 2026 / 2027）
struct EditorCandidate {
    QString exePath;
    QString displayName;  // "Photoshop 2027"
    QString version;      // 年份（如 "2027"）；取不到为空
    QString source;       // override / app_paths / scan
    bool exists = false;
    bool recommended = false;  // 自动选择时会用的那个
};

// 该扩展名（含点，如 ".psd"）的首选编辑器；找不到时 exePath 为空
Editor Find(const QString& ext);

// 不扫描磁盘的快速版本：用户覆盖 / 上次设置页扫描留下的缓存 / App Paths 注册表。
// 打开图片的路径只能用它——绝不能在需要看图的同步流程里遍历安装目录。
Editor FindFast(const QString& ext);

// 该格式的所有候选（用于设置页列表 / 多编辑器切换）
QStringList Candidates(const QString& ext);

// 带版本 / 来源 / 是否推荐的完整候选列表（MCP 与设置页共用）
QVector<EditorCandidate> CandidatesDetailed(const QString& ext);

// 启动编辑器打开文件。成功返回 true；失败写 err。
// 注意：路径白名单在调用方（MCP 侧）负责，这里只管启动。
bool Launch(const QString& ext, const QString& filePath, QString* err = nullptr);

// 设置页用：该格式登记过的用户覆盖（空 = 自动探测）
QString UserOverride(const QString& ext);
void SetUserOverride(const QString& ext, const QString& exePath);
void ClearUserOverride(const QString& ext);

// 本机支持「用编辑器打开」的格式（含点）
QStringList SupportedExtensions();

}  // namespace openwith
}  // namespace v233
