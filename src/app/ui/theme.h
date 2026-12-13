// theme.h — 主题与样式表
//
// 所有颜色/尺寸都来自 tokens.h（由 tools/gen-tokens.ps1 从 docs/art/tokens.json 生成）。
// 这里不写死任何色值：改视觉 = 改 tokens.json + 重跑生成脚本。
#pragma once

#include <QColor>
#include <QString>

#include "tokens.h"

class QApplication;

namespace v233 {
namespace cfg { enum class ThemeMode; }
namespace ui {

// 三态：跟随系统 / 深色 / 浅色（跟随系统读 Qt 的 colorScheme，Windows 改主题就能收到）
enum class Mode { System, Dark, Light, Pink };

Mode CurrentMode();      // 配置值（可能是 System）
bool IsDark();           // 解析后的实际主题
void SetMode(Mode mode);
void SetMode(cfg::ThemeMode preference);
void ToggleMode();

const Theme& Current();

// 设置窗口专用的 QSS（与主窗口共用同一套 token；单独拼，避免主样式表继续膨胀）
QString SettingsStyleSheet();

// tokens 里的 0xAARRGGBB -> QColor
inline QColor C(uint32_t argb) {
    return QColor(static_cast<int>((argb >> 16) & 0xFF), static_cast<int>((argb >> 8) & 0xFF),
                  static_cast<int>(argb & 0xFF), static_cast<int>((argb >> 24) & 0xFF));
}

// 全局样式表（工具栏/状态栏/侧栏/胶片条/滚动条/对话框）
QString StyleSheet();

// 应用当前主题：设置调色板与样式表
void Apply(QApplication& app);

}  // namespace ui
}  // namespace v233
