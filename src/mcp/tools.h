// tools.h — MCP 只读工具集（V1.1 M5-B）
//
// 四个工具：list / info / render / doctor。全部只读，写操作一个都没有。
// 路径白名单由 main.cpp 在调用前检查（sandbox 逻辑集中在一处）。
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

}  // namespace mcp
}  // namespace v233
