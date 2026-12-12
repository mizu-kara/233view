// log.h — 运行日志
//
// 只给看图器用。**缩略图扩展绝不写日志**（它跑在 dllhost 里，
// 写盘既慢又不可靠，还容易触发杀软），这是项目规范里的红线。
//
// 日志位置：
//   %LOCALAPPDATA%\233View\logs\app-YYYYMMDD.log
//   写不了就退到 %TEMP%\233View-logs\
//   V233_LOG=<目录> 可覆盖
//
// 同时镜像到 OutputDebugString，DebugView 里能实时看。
#pragma once

#include <QString>

namespace v233 {
namespace log {

// 建目录并写启动行。可重复调用。
void Init();

// 当前实际写入的文件路径（失败时为空）
QString FilePath();

// 实际写日志的目录。Init 前调用返回按当前环境解析出的目录（不落盘）。
// 设置页展示/打开日志目录必须走这里，别再单独用 QStandardPaths 算——
// 两处来源一旦分叉，用户就会"拿不到 log"。
QString Dir();

// 写一行。level: INFO / WARN / ERROR
void Write(const char* level, const QString& tag, const QString& message);

void Info(const QString& tag, const QString& message);
void Warn(const QString& tag, const QString& message);
void Error(const QString& tag, const QString& message);

// 按钮/动作被触发。tag 固定为 action，方便 grep
void Action(const QString& name, const QString& extra = QString());

}  // namespace log
}  // namespace v233
