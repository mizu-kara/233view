// tools.h — MCP 只读工具集（V1.1 M5-B）
//
// 只读：list / info / render / doctor
// 设置：get_settings / list_editors（只读）与 set_open_with / reset_open_with /
//       set_setting / undo_last_setting（写，只改 233View 自己的设置白名单）
// 路径白名单由 tools.cpp 的 IsPathAllowed 统一检查。
#pragma once

#include <QJsonObject>
#include <QString>

namespace v233 {
namespace mcp {

// 允许访问的根目录（%USERPROFILE% 下的四个常用位置 + 配置里追加的）
QStringList AllowedRoots();
bool IsPathAllowed(const QString& path);
QString SandboxError(const QString& path);

// v233_list: { dir, recursive?, ext?, limit? }
QJsonObject ToolList(const QJsonObject& args);

// v233_info: { path, stats? }
QJsonObject ToolInfo(const QJsonObject& args);

// v233_render: { path, detail?, page?, image_format? } —— 返回 PNG base64
QJsonObject ToolRender(const QJsonObject& args);

// v233_doctor: {} —— 本机能力矩阵
QJsonObject ToolDoctor(const QJsonObject& args);

// v233_get_settings: {}
QJsonObject ToolGetSettings(const QJsonObject& args);

// v233_list_editors: { ext }
QJsonObject ToolListEditors(const QJsonObject& args);

// v233_set_open_with: { ext, exe_path, confirm? }
QJsonObject ToolSetOpenWith(const QJsonObject& args);

// v233_reset_open_with: { ext, confirm? }
QJsonObject ToolResetOpenWith(const QJsonObject& args);

// v233_set_setting: { key, value, confirm? }
QJsonObject ToolSetSetting(const QJsonObject& args);

// v233_undo_last_setting: { confirm? }
QJsonObject ToolUndoLastSetting(const QJsonObject& args);

}  // namespace mcp
}  // namespace v233
