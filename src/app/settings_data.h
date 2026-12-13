// settings_data.h — 设置项的内存模型与持久化
//
// 存储位置：%APPDATA%\233View\settings.ini（QSettings IniFormat，不用注册表）。
// 纪律（docs/07-设置规划 §5）：
//   1. 原子写：先写 .tmp 再 rename，避免断电留半截文件
//   2. 覆盖前把现有文件复制成 .bak，只留一份
//   3. 主文件解析出 0 个键而 .bak 有键 → 用 .bak 并记日志
//   4. 未知键原样保留（降级回旧版不该丢配置）
#pragma once

#include <QString>
#include <QSize>

namespace v233 {
namespace cfg {

// 与 docs/09-多语言与文案对照.md §1 的语言清单一一对应
enum class Lang { Follow = 0, ZhHans, ZhHant, Ja, En, It };

// 主题三态：跟随系统 / 深色 / 浅色
enum class ThemeMode { Follow = 0, Dark, Light, Pink };

// 界面缩放：需要重启才生效（QT_SCALE_FACTOR 必须在 QApplication 之前设）
enum class Scale { Follow = 0, S100, S125, S150 };

struct Config {
    Lang lang = Lang::Follow;
    ThemeMode theme = ThemeMode::Follow;
    Scale scale = Scale::Follow;
    int cacheCapMb = 512;              // 0 = 不限制
    QSize windowSize = QSize(0, 0);    // 0 = 用默认尺寸
    int lastPage = 0;

    static Config& Get();
    static const Config& Peek();

    // 读 ini；解析失败按 §5.3 回退
    void Load();
    // 写 ini；走 .tmp + rename，并留 .bak
    void Save() const;

    static QString IniPath();
    static QString CacheDir();
    static QString LogDir();

    // 供 main() 在 QApplication 之前取缩放倍率；返回空串表示跟随系统
    static QString PeekScaleFactor();
    // 语言 / 主题 / 缩放 的 ini 字面量
    static QString LangCode(Lang v);
    static Lang LangFromCode(const QString& code);
    static QString ScaleValue(Scale v);
    static Scale ScaleFromValue(const QString& value);
};

}  // namespace cfg
}  // namespace v233
