// main.cpp — 233View.Mcp.exe：MCP 只读服务（V1.1 M5-B）
//
// 传输：stdio，一行一条 JSON-RPC 2.0。
// 设计见 docs/11 §2；这里只实现只读面（list / info / render / doctor），
// 动作面（edit_in / open_in_viewer）留到 V2.1。
//
// 三条纪律：
//   1. 只读：永不写用户文件
//   2. 白名单：任何路径先过 IsPathAllowed，越界直接拒
//   3. 不联网：进程不含 ws2_32（发版检查项）
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <cstdio>
#include <iostream>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include "tools.h"
#include "agent_pipe.h"
#include "mcp_control.h"
#include "v233/decoder_registry.h"
#include "v233/version.h"

namespace {

constexpr const char* kProtocolVersion = "2025-06-18";

// 用显式构造而不是深层初始化列表：后者括号层数极易错位。
QJsonObject Prop(const QString& type, const QString& desc = QString()) {
    QJsonObject o;
    o.insert(QStringLiteral("type"), type);
    if (!desc.isEmpty()) o.insert(QStringLiteral("description"), desc);
    return o;
}

QJsonObject Schema(const QJsonObject& properties, const QStringList& required) {
    QJsonObject s;
    s.insert(QStringLiteral("type"), QStringLiteral("object"));
    s.insert(QStringLiteral("properties"), properties);
    if (!required.isEmpty()) {
        QJsonArray req;
        for (const QString& r : required) req.append(r);
        s.insert(QStringLiteral("required"), req);
    }
    return s;
}

// description 写成「什么时候用我」，不只是「我做什么」（docs/11 §2.3）
QJsonArray ToolDefinitions() {
    QJsonArray tools;

    // ---- v233_list
    {
        QJsonObject props;
        props.insert(QStringLiteral("dir"),
                     Prop(QStringLiteral("string"), QStringLiteral("要列出的目录绝对路径")));
        props.insert(QStringLiteral("recursive"), Prop(QStringLiteral("boolean")));
        props.insert(QStringLiteral("ext"),
                     Prop(QStringLiteral("string"), QStringLiteral("扩展名过滤，如 .psd,.ai")));
        props.insert(QStringLiteral("limit"), Prop(QStringLiteral("integer")));

        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_list"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("列出目录里的图片文件（路径/格式/大小/修改时间）。"
                                   "先用它发现文件，再决定对哪个调 v233_info 或 v233_render。"
                                   "只能访问用户的图片、桌面、下载、文档四个目录。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(props, {QStringLiteral("dir")}));
        tools.append(tool);
    }

    // ---- v233_info
    {
        QJsonObject props;
        props.insert(QStringLiteral("path"), Prop(QStringLiteral("string")));
        props.insert(QStringLiteral("stats"),
                     Prop(QStringLiteral("boolean"),
                          QStringLiteral("额外算 flat_ratio 与主色，稍慢")));

        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_info"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("读取图片元数据（尺寸/格式/色彩模式/位深/层数/页数），"
                                   "可选统计（flat_ratio 近乎纯色、dominant_colors 主色、alpha）。"
                                   "几乎免费——先调它决定要不要看图、看多细。"
                                   "agent 自己能读的格式（PNG/JPG）直接读文件，不必调本工具；"
                                   "PSD/PSB/AI/PDF/EPS/SVG 这类读不了的才用它。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(props, {QStringLiteral("path")}));
        tools.append(tool);
    }

    // ---- v233_render
    {
        QJsonObject props;
        props.insert(QStringLiteral("path"), Prop(QStringLiteral("string")));
        {
            QJsonObject d = Prop(QStringLiteral("string"));
            QJsonArray en;
            en.append(QStringLiteral("thumb"));
            en.append(QStringLiteral("overview"));
            en.append(QStringLiteral("normal"));
            d.insert(QStringLiteral("enum"), en);
            d.insert(QStringLiteral("description"),
                     QStringLiteral("overview=长边1024（默认）；normal=2048 看小字；thumb=256"));
            props.insert(QStringLiteral("detail"), d);
        }
        props.insert(QStringLiteral("page"),
                     Prop(QStringLiteral("integer"),
                          QStringLiteral("多页/多画板文档的页号，从 0 开始")));
        {
            QJsonObject f = Prop(QStringLiteral("string"));
            QJsonArray en;
            en.append(QStringLiteral("png"));
            en.append(QStringLiteral("jpeg"));
            f.insert(QStringLiteral("enum"), en);
            props.insert(QStringLiteral("image_format"), f);
        }

        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_render"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("把 PSD/PSB/AI/PDF/EPS/SVG 渲染成 agent 能看的图片（PNG/JPEG，base64）。"
                                   "detail 从 overview 开始；要读小字才用 normal；thumb 用于判断这是什么。"
                                   "返回里 degraded=true 表示拿到的是降级画面（无合并图像或超限），"
                                   "不要基于它判断颜色和细节。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(props, {QStringLiteral("path")}));
        tools.append(tool);
    }

    // ---- v233_doctor
    {
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_doctor"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("报告本机能力：已加载的解码器、加载失败的插件、允许访问的目录、可用工具。"
                                   "某个格式调不通，或想知道这台机器能做什么时先调它。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(QJsonObject{}, {}));
        tools.append(tool);
    }

    // ---- v233_get_settings
    {
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_get_settings"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("读取 233View 当前设置：主题 / 语言 / 缓存上限、"
                                   "每个格式当前的打开方式、允许修改的设置项。"
                                   "改设置之前先调它看现状。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(QJsonObject{}, {}));
        tools.append(tool);
    }

    // ---- v233_list_editors
    {
        QJsonObject props;
        props.insert(QStringLiteral("ext"),
                     Prop(QStringLiteral("string"), QStringLiteral("格式扩展名，如 .psd")));
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_list_editors"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("列出该格式所有已安装的编辑器候选（例如 Photoshop 2026 和 2027），"
                                   "含 exe_path、display_name、version、recommended。"
                                   "用户说「换成 2027」时先调它，把选项说给用户；"
                                   "不要自己猜路径。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(props, {QStringLiteral("ext")}));
        tools.append(tool);
    }

    // ---- v233_set_open_with
    {
        QJsonObject props;
        props.insert(QStringLiteral("ext"),
                     Prop(QStringLiteral("string"),
                          QStringLiteral("格式，如 .psd；多个用逗号：.psd,.psb")));
        props.insert(QStringLiteral("exe_path"),
                     Prop(QStringLiteral("string"),
                          QStringLiteral("必须是 v233_list_editors 返回的候选 exe_path 之一")));
        props.insert(QStringLiteral("confirm"),
                     Prop(QStringLiteral("boolean"),
                          QStringLiteral("默认 false = 只返回差异（dry-run）；用户确认后才传 true")));
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_set_open_with"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("修改 233View 的「用…打开」设置（settings.ini 的 open/<ext>）。"
                                   "两段式：先不带 confirm 调用，把 before/after 给用户看并等用户同意，"
                                   "再带 confirm=true 落盘。只能从 v233_list_editors 的候选里选，"
                                   "不接受任意 exe。只影响 233View，不改系统文件关联。"));
        tool.insert(QStringLiteral("inputSchema"),
                    Schema(props, {QStringLiteral("ext"), QStringLiteral("exe_path")}));
        tools.append(tool);
    }

    // ---- v233_reset_open_with
    {
        QJsonObject props;
        props.insert(QStringLiteral("ext"), Prop(QStringLiteral("string")));
        props.insert(QStringLiteral("confirm"), Prop(QStringLiteral("boolean")));
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_reset_open_with"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("清除某个格式的手动指定，恢复自动探测。"
                                   "同样先 dry-run，用户确认后带 confirm=true。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(props, {QStringLiteral("ext")}));
        tools.append(tool);
    }

    // ---- v233_set_setting
    {
        QJsonObject props;
        QJsonObject key;
        key.insert(QStringLiteral("type"), QStringLiteral("string"));
        key.insert(QStringLiteral("enum"),
                   QJsonArray{QStringLiteral("theme"), QStringLiteral("language"),
                              QStringLiteral("cache_cap_mb")});
        key.insert(QStringLiteral("description"),
                   QStringLiteral("主题 dark/light/pink/follow；语言 zh-Hans/zh-Hant/ja/en/it/follow；"
                                  "缓存上限 0/256/512/1024/2048"));
        props.insert(QStringLiteral("key"), key);
        props.insert(QStringLiteral("value"), Prop(QStringLiteral("string")));
        props.insert(QStringLiteral("confirm"), Prop(QStringLiteral("boolean")));
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_set_setting"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("修改 233View 的少量全局设置（主题 / 语言 / 缓存上限）。"
                                   "先不带 confirm 调用看 before/after，用户同意后再 confirm=true。"));
        tool.insert(QStringLiteral("inputSchema"),
                    Schema(props, {QStringLiteral("key"), QStringLiteral("value")}));
        tools.append(tool);
    }

    // ---- v233_undo_last_setting
    {
        QJsonObject props;
        props.insert(QStringLiteral("confirm"), Prop(QStringLiteral("boolean")));
        QJsonObject tool;
        tool.insert(QStringLiteral("name"), QStringLiteral("v233_undo_last_setting"));
        tool.insert(QStringLiteral("description"),
                    QStringLiteral("撤销上一次经 MCP 修改的 233View 设置（最多保留 20 条历史）。"
                                   "先不带 confirm 调用看将撤销什么，用户同意后 confirm=true。"));
        tool.insert(QStringLiteral("inputSchema"), Schema(props, {}));
        tools.append(tool);
    }

    return tools;
}

QJsonObject MakeResult(const QJsonValue& id, const QJsonObject& payload) {
    QJsonObject o;
    o.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("result"), payload);
    return o;
}

QJsonObject MakeError(const QJsonValue& id, int code, const QString& message) {
    QJsonObject err;
    err.insert(QStringLiteral("code"), code);
    err.insert(QStringLiteral("message"), message);
    QJsonObject o;
    o.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("error"), err);
    return o;
}

void Send(const QJsonObject& obj) {
    const QByteArray line = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

// MCP tools/call 的结果形状：content 数组 + isError。
// render 的图片走 image 内容块，元数据单独一个 text 块。
QJsonObject WrapToolResult(const QJsonObject& payload) {
    const bool ok = payload.value(QStringLiteral("ok")).toBool(true);
    QJsonArray content;

    const QString b64 = payload.value(QStringLiteral("base64")).toString();
    QJsonObject meta = payload;
    meta.remove(QStringLiteral("base64"));

    QJsonObject text;
    text.insert(QStringLiteral("type"), QStringLiteral("text"));
    text.insert(QStringLiteral("text"),
                QString::fromUtf8(QJsonDocument(meta).toJson(QJsonDocument::Indented)));

    if (!b64.isEmpty()) {
        QJsonObject img;
        img.insert(QStringLiteral("type"), QStringLiteral("image"));
        img.insert(QStringLiteral("data"), b64);
        img.insert(QStringLiteral("mimeType"),
                   payload.value(QStringLiteral("mime")).toString(QStringLiteral("image/png")));
        content.append(img);
    }
    content.append(text);

    QJsonObject out;
    out.insert(QStringLiteral("content"), content);
    out.insert(QStringLiteral("isError"), !ok);
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("233View.Mcp"));

    // stdout/stdin 走二进制，避免文本模式改写字节（PNG base64 与中文都会坏）
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    // 插件目录：exe 同级 decoders\（与 GUI 共用同一份）
    const QString exeDir = QCoreApplication::applicationDirPath();
    v233::plugin::Initialize((exeDir + QStringLiteral("/decoders")).toStdWString());

    // 本机状态通道：连不上 GUI 也照常工作
    QString clientName = v233::agentpipe::ParentProcessName();
    const QString lowerClient = clientName.toLower();
    if (lowerClient == QStringLiteral("claude.exe")) clientName = QStringLiteral("Claude Desktop");
    else if (lowerClient == QStringLiteral("cursor.exe")) clientName = QStringLiteral("Cursor");
    else if (clientName.isEmpty()) clientName = QStringLiteral("AI 客户端");
    v233::agentpipe::StartClient(clientName);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(line), &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
            Send(MakeError(QJsonValue::Null, -32700, QStringLiteral("JSON 解析失败")));
            continue;
        }
        const QJsonObject req = doc.object();
        const QString method = req.value(QStringLiteral("method")).toString();
        const QJsonValue id = req.value(QStringLiteral("id"));
        const bool isNotification = id.isUndefined() || id.isNull();

        if (method == QStringLiteral("initialize")) {
            QJsonObject caps;
            caps.insert(QStringLiteral("tools"), QJsonObject());

            QJsonObject serverInfo;
            serverInfo.insert(QStringLiteral("name"), QStringLiteral("233view"));
            serverInfo.insert(QStringLiteral("version"), QStringLiteral(V233_VERSION_STRING));

            QJsonObject result;
            result.insert(QStringLiteral("protocolVersion"), QString::fromLatin1(kProtocolVersion));
            result.insert(QStringLiteral("capabilities"), caps);
            result.insert(QStringLiteral("serverInfo"), serverInfo);
            result.insert(QStringLiteral("instructions"),
                          QStringLiteral("233VIEW 的图片与设置服务。看图：先 v233_info 看尺寸、"
                                         "色彩模式、是否需要看图，再 v233_render 取画面"
                                         "（detail 从 overview 开始，别一上来就 normal）。"
                                         "改设置：先 v233_get_settings 看现状；改打开方式前用 "
                                         "v233_list_editors 列出所有已装版本并把选项说给用户；"
                                         "用户确认后带 confirm=true 再调用 v233_set_open_with / "
                                         "v233_set_setting；调用完再 v233_get_settings 复核。"
                                         "绝不自己猜 exe 路径，绝不改用户文件。"
                                         "只能访问用户的图片、桌面、下载、文档目录。"
                                         "degraded=true 时不要用返回的画面判断颜色或细节。"));
            Send(MakeResult(id, result));
        } else if (method == QStringLiteral("notifications/initialized") ||
                   method == QStringLiteral("initialized")) {
            // 通知无需响应
        } else if (method == QStringLiteral("tools/list")) {
            QJsonObject result;
            result.insert(QStringLiteral("tools"), ToolDefinitions());
            Send(MakeResult(id, result));
        } else if (method == QStringLiteral("tools/call")) {
            const QJsonObject params = req.value(QStringLiteral("params")).toObject();
            const QString name = params.value(QStringLiteral("name")).toString();
            const QJsonObject args = params.value(QStringLiteral("arguments")).toObject();

            QJsonObject payload;
            if (!v233::mcpctl::Enabled()) {
                payload = QJsonObject{{QStringLiteral("ok"), false},
                                      {QStringLiteral("code"), QStringLiteral("mcp_disabled")},
                                      {QStringLiteral("message"),
                                       QStringLiteral("MCP 连接已在 233View 设置里关闭")}};
            } else if (name == QStringLiteral("v233_list")) {
                payload = v233::mcp::ToolList(args);
            } else if (name == QStringLiteral("v233_info")) {
                payload = v233::mcp::ToolInfo(args);
            } else if (name == QStringLiteral("v233_render")) {
                payload = v233::mcp::ToolRender(args);
            } else if (name == QStringLiteral("v233_doctor")) {
                payload = v233::mcp::ToolDoctor(args);
            } else if (name == QStringLiteral("v233_get_settings")) {
                payload = v233::mcp::ToolGetSettings(args);
            } else if (name == QStringLiteral("v233_list_editors")) {
                payload = v233::mcp::ToolListEditors(args);
            } else if (name == QStringLiteral("v233_set_open_with")) {
                payload = v233::mcp::ToolSetOpenWith(args);
            } else if (name == QStringLiteral("v233_reset_open_with")) {
                payload = v233::mcp::ToolResetOpenWith(args);
            } else if (name == QStringLiteral("v233_set_setting")) {
                payload = v233::mcp::ToolSetSetting(args);
            } else if (name == QStringLiteral("v233_undo_last_setting")) {
                payload = v233::mcp::ToolUndoLastSetting(args);
            } else {
                Send(MakeError(id, -32601, QStringLiteral("未知工具：%1").arg(name)));
                continue;
            }
            Send(MakeResult(id, WrapToolResult(payload)));
            v233::agentpipe::NotifyToolCall(
                name, payload.value(QStringLiteral("ok")).toBool(true));
        } else if (isNotification) {
            // 其他通知忽略
        } else {
            Send(MakeError(id, -32601, QStringLiteral("未知方法：%1").arg(method)));
        }
    }
    return 0;
}
