// agent_pipe.h — 233View GUI ↔ 233View.Mcp 的本机状态通道
//
// 传输：Windows 命名管道 \\.\pipe\v233.233View（仅本机、当前用户）。
// GUI 侧监听；MCP 进程启动后连上来发 hello，随后每 5 秒心跳。
// 用途：设置页显示连接状态、最近调用；AI 改设置后通知 GUI 刷新。
#pragma once

#include <QString>
#include <QStringList>

#include <functional>

namespace v233 {
namespace agentpipe {

struct Status {
    int active = 0;            // 当前活跃连接数
    QString client;            // 最近连上的客户端名
    quint32 pid = 0;
    QString version;           // MCP 版本
    int tools = 0;
    qint64 connectedAtMs = 0;  // 最近连接的建立时间
    qint64 lastHeartbeatMs = 0;
    qint64 lastCallMs = 0;     // 最近一次工具调用（全局）
    QString lastTool;
    bool lastCallOk = true;
};

// ---- GUI 侧（233View.exe）
Status GetStatus();
void StartServer();
void SetSettingsChangedHook(std::function<void()> hook);

// ---- MCP 侧（233View.Mcp.exe）
void StartClient(const QString& clientName);
bool ViewerConnected();
void NotifySettingsChanged(const QStringList& keys);
void NotifyToolCall(const QString& tool, bool ok);
QString ParentProcessName();

}  // namespace agentpipe
}  // namespace v233
