// icons.h — 图标加载与着色
//
// 工具栏 SVG 在 Figma 里是浅色图形（按当前前景色着色），
// 文件格式图标保留各自配色。两者都从 Qt 资源里取，不依赖磁盘路径。
#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>

namespace v233 {
namespace ui {

// 工具栏图标：渲染后按 color 重新着色（主题切换时重新取）
QPixmap ToolbarPixmap(const QString& name, int size, uint32_t color);
QIcon ToolbarIcon(const QString& name, int size, uint32_t color);
QPixmap SettingsNavPixmap(const QString& name, int size, uint32_t color);

// 窗口按钮图标（最小化/最大化/还原/关闭）

// 文件格式图标：保留设计配色。ext 传 "psd"/"ai"/"pdf"…（小写，无点）
QPixmap FormatPixmap(const QString& ext, int size);

// App 图标（黑底黄星）
QPixmap AppPixmap(int size);

}  // namespace ui
}  // namespace v233
