#include "agent_pipe.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "mcp_control.h"
#include "v233/version.h"

namespace v233 {
namespace agentpipe {
namespace {

constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\v233.233View";
constexpr int kToolCount = 10;

qint64 NowMs() {
    return QDateTime::currentMSecsSinceEpoch();
}

bool WriteJson(HANDLE h, const QJsonObject& obj) {
    if (!h || h == INVALID_HANDLE_VALUE) return false;
    QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    bytes.append('\n');
    DWORD written = 0;
    const BOOL ok = WriteFile(h, bytes.constData(), static_cast<DWORD>(bytes.size()),
                              &written, nullptr);
    return ok && written == static_cast<DWORD>(bytes.size());
}

// ------------------------------------------------------------ GUI 侧服务器

struct ConnInfo {
    QString client;
    quint32 pid = 0;
    QString version;
    int tools = 0;
    qint64 connectedAtMs = 0;
    qint64 lastHeartbeatMs = 0;
};

std::mutex g_mu;
std::map<qint64, ConnInfo> g_conns;
qint64 g_seq = 0;
qint64 g_latestConn = 0;
qint64 g_lastCallMs = 0;
QString g_lastTool;
bool g_lastCallOk = true;

std::mutex g_hookMu;
std::function<void()> g_settingsHook;
std::atomic<bool> g_serverStarted{false};

void ServeConnection(HANDLE h, qint64 id) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_conns[id] = ConnInfo{};
        g_latestConn = id;
    }

    std::string buffer;
    char chunk[4096];
    for (;;) {
        DWORD got = 0;
        const BOOL ok = ReadFile(h, chunk, sizeof(chunk), &got, nullptr);
        if (!ok || got == 0) break;
        buffer.append(chunk, got);
        if (buffer.size() > 1024 * 1024) buffer.clear();

        size_t nl = 0;
        while ((nl = buffer.find('\n')) != std::string::npos) {
            std::string line = buffer.substr(0, nl);
            buffer.erase(0, nl + 1);
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;

            QJsonParseError perr{};
            const QJsonDocument doc =
                QJsonDocument::fromJson(QByteArray::fromStdString(line), &perr);
            if (perr.error != QJsonParseError::NoError || !doc.isObject()) continue;
            const QJsonObject msg = doc.object();
            const QString type = msg.value(QStringLiteral("type")).toString();

            if (type == QStringLiteral("hello")) {
                {
                    std::lock_guard<std::mutex> lk(g_mu);
                    ConnInfo& info = g_conns[id];
                    info.client = msg.value(QStringLiteral("client")).toString();
                    info.pid = static_cast<quint32>(msg.value(QStringLiteral("pid")).toInt());
                    info.version = msg.value(QStringLiteral("version")).toString();
                    info.tools = msg.value(QStringLiteral("tools")).toInt();
                    info.connectedAtMs = NowMs();
                    info.lastHeartbeatMs = NowMs();
                    g_latestConn = id;
                }
                WriteJson(h, QJsonObject{
                                  {QStringLiteral("type"), QStringLiteral("welcome")},
                                  {QStringLiteral("allow_settings"), mcpctl::AllowWrite()},
                                  {QStringLiteral("revision"), mcpctl::Revision()}});
            } else if (type == QStringLiteral("heartbeat")) {
                std::lock_guard<std::mutex> lk(g_mu);
                auto it = g_conns.find(id);
                if (it != g_conns.end()) it->second.lastHeartbeatMs = NowMs();
                WriteJson(h, QJsonObject{{QStringLiteral("type"), QStringLiteral("pong")},
                                         {QStringLiteral("ts"), static_cast<double>(NowMs())}});
            } else if (type == QStringLiteral("tool_call")) {
                {
                    std::lock_guard<std::mutex> lk(g_mu);
                    g_lastCallMs = NowMs();
                    g_lastTool = msg.value(QStringLiteral("tool")).toString();
                    g_lastCallOk = msg.value(QStringLiteral("ok")).toBool(true);
                }
            } else if (type == QStringLiteral("settings_changed")) {
                std::function<void()> hook;
                {
                    std::lock_guard<std::mutex> lk(g_hookMu);
                    hook = g_settingsHook;
                }
                if (hook) hook();
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_conns.erase(id);
        if (g_latestConn == id) {
            g_latestConn = g_conns.empty() ? 0 : g_conns.rbegin()->first;
        }
    }
    DisconnectNamedPipe(h);
    CloseHandle(h);
}

void ServerLoop() {
    for (;;) {
        HANDLE h = CreateNamedPipeW(
            kPipeName, PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            Sleep(1000);
            continue;
        }
        const BOOL connected = ConnectNamedPipe(h, nullptr)
                                   ? TRUE
                                   : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (!connected) {
            CloseHandle(h);
            continue;
        }
        qint64 id = 0;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            id = ++g_seq;
        }
        std::thread(ServeConnection, h, id).detach();
    }
}

// ------------------------------------------------------------ MCP 侧客户端

std::mutex g_pipeMu;
HANDLE g_pipe = nullptr;
std::atomic<bool> g_connected{false};
QString g_clientName;
std::once_flag g_clientOnce;

void CloseClientPipe() {
    std::lock_guard<std::mutex> lk(g_pipeMu);
    if (g_pipe) {
        CloseHandle(g_pipe);
        g_pipe = nullptr;
    }
    g_connected = false;
}

bool WriteClient(const QJsonObject& obj) {
    std::lock_guard<std::mutex> lk(g_pipeMu);
    if (!g_pipe) {
        g_connected = false;
        return false;
    }
    QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    bytes.append('\n');
    DWORD written = 0;
    const BOOL ok = WriteFile(g_pipe, bytes.constData(), static_cast<DWORD>(bytes.size()),
                              &written, nullptr);
    if (!ok || written != static_cast<DWORD>(bytes.size())) {
        CloseHandle(g_pipe);
        g_pipe = nullptr;
        g_connected = false;
        return false;
    }
    return true;
}

void ClientLoop(QString clientName) {
    for (;;) {
        if (!mcpctl::Enabled()) {
            CloseClientPipe();
            Sleep(2000);
            continue;
        }
        HANDLE h = CreateFileW(kPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            g_connected = false;
            Sleep(2000);
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(g_pipeMu);
            g_pipe = h;
        }
        g_connected = true;

        const QJsonObject hello{
            {QStringLiteral("type"), QStringLiteral("hello")},
            {QStringLiteral("pid"), static_cast<int>(GetCurrentProcessId())},
            {QStringLiteral("version"), QString::fromLatin1(V233_VERSION_STRING)},
            {QStringLiteral("tools"), kToolCount},
            {QStringLiteral("client"), clientName}};
        if (!WriteClient(hello)) {
            CloseClientPipe();
            Sleep(1500);
            continue;
        }

        qint64 nextBeat = NowMs() + 5000;
        std::string buffer;
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) break;
            if (avail > 0) {
                char tmp[4096];
                DWORD got = 0;
                const DWORD want = (std::min)(static_cast<DWORD>(sizeof(tmp)), avail);
                if (!ReadFile(h, tmp, want, &got, nullptr) || got == 0) break;
                buffer.append(tmp, got);
                size_t nl = 0;
                while ((nl = buffer.find('\n')) != std::string::npos) {
                    // GUI 只会回 welcome / pong，这里不需要处理，清掉已读行
                    buffer.erase(0, nl + 1);
                }
                if (buffer.size() > 64 * 1024) buffer.clear();
            }
            if (NowMs() >= nextBeat) {
                if (!WriteClient(QJsonObject{
                        {QStringLiteral("type"), QStringLiteral("heartbeat")},
                        {QStringLiteral("ts"), static_cast<double>(NowMs())}})) {
                    break;
                }
                nextBeat = NowMs() + 5000;
            }
            Sleep(150);
        }
        CloseClientPipe();
        Sleep(1500);
    }
}

}  // namespace

Status GetStatus() {
    Status st;
    std::lock_guard<std::mutex> lk(g_mu);
    st.active = static_cast<int>(g_conns.size());
    st.lastCallMs = g_lastCallMs;
    st.lastTool = g_lastTool;
    st.lastCallOk = g_lastCallOk;
    auto it = g_conns.find(g_latestConn);
    if (it == g_conns.end() && !g_conns.empty()) it = std::prev(g_conns.end());
    if (it != g_conns.end()) {
        st.client = it->second.client;
        st.pid = it->second.pid;
        st.version = it->second.version;
        st.tools = it->second.tools;
        st.connectedAtMs = it->second.connectedAtMs;
        st.lastHeartbeatMs = it->second.lastHeartbeatMs;
    }
    return st;
}

void StartServer() {
    if (g_serverStarted.exchange(true)) return;
    std::thread(ServerLoop).detach();
}

void SetSettingsChangedHook(std::function<void()> hook) {
    std::lock_guard<std::mutex> lk(g_hookMu);
    g_settingsHook = std::move(hook);
}

void StartClient(const QString& clientName) {
    std::call_once(g_clientOnce, [clientName] {
        std::thread(ClientLoop, clientName).detach();
    });
}

bool ViewerConnected() {
    return g_connected.load();
}

void NotifySettingsChanged(const QStringList& keys) {
    QJsonArray arr;
    for (const QString& k : keys) arr.append(k);
    WriteClient(QJsonObject{{QStringLiteral("type"), QStringLiteral("settings_changed")},
                            {QStringLiteral("keys"), arr}});
}

void NotifyToolCall(const QString& tool, bool ok) {
    WriteClient(QJsonObject{{QStringLiteral("type"), QStringLiteral("tool_call")},
                            {QStringLiteral("tool"), tool},
                            {QStringLiteral("ok"), ok}});
}

QString ParentProcessName() {
    const DWORD myPid = GetCurrentProcessId();
    DWORD parentPid = 0;
    QString parentName;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return QString();
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == myPid) {
                parentPid = pe.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    if (parentPid != 0) {
        PROCESSENTRY32W pe2{};
        pe2.dwSize = sizeof(pe2);
        if (Process32FirstW(snap, &pe2)) {
            do {
                if (pe2.th32ProcessID == parentPid) {
                    parentName = QString::fromWCharArray(pe2.szExeFile);
                    break;
                }
            } while (Process32NextW(snap, &pe2));
        }
    }
    CloseHandle(snap);
    return parentName;
}

}  // namespace agentpipe
}  // namespace v233
