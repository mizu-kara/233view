// mcp_control.h — MCP 开关、可写设置白名单、改动历史与撤销（GUI 与 MCP 共用）
//
// 只读写 settings.ini 与 mcp-history.json，不碰注册表、文件关联或用户文件。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace v233 {
namespace mcpctl {

// ---- 开关（settings.ini 的 mcp/enabled、mcp/allow_write；缺省均为开）
bool Enabled();
void SetEnabled(bool on);
bool AllowWrite();
void SetAllowWrite(bool on);

// ---- 可写设置白名单（对外 key：theme / language / cache_cap_mb）
bool IsWritableKey(const QString& key);
QString IniKeyFor(const QString& key);
QString ReadSetting(const QString& key, bool* ok = nullptr);
bool ValidateSetting(const QString& key, const QString& value, QString* allowed = nullptr);
bool WriteSetting(const QString& key, const QString& value, QString* err = nullptr);
QStringList WritableKeys();

// ---- 打开方式在 settings.ini 里的键名（与 open_with.cpp 的 OverrideKey 一致）
QString OpenWithKey(const QString& ext);

// ---- 修订号
int Revision();
int BumpRevision();

// ---- 改动历史（最近 20 条，%LOCALAPPDATA%\233View\mcp-history.json）
struct Change {
    QString key;     // open/<ext> 或 ini 键（appearance/theme 等）
    QString before;  // 空 = 原来没有这个覆盖
    QString after;
};

struct HistoryEntry {
    QString time;   // ISO 时间
    QString tool;   // 触发它的 MCP 工具名
    QString summary;
    QVector<Change> changes;
};

QVector<HistoryEntry> History();
void RecordHistory(const HistoryEntry& entry);
bool UndoLast(QString* summary, QString* err = nullptr);

// ---- 客户端配置检测（只读，辅助连接状态）
QStringList ConfiguredClients();
QString McpExePath();

}  // namespace mcpctl
}  // namespace v233
