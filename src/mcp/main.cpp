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

#include <fcntl.h>
#include <io.h>

#include "tools.h"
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
                          QStringLiteral("233VIEW 的图片只读服务。工作流：先 v233_info 看尺寸、"
                                         "色彩模式、是否需要看图，再 v233_render 取画面"
                                         "（detail 从 overview 开始，别一上来就 normal）。"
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
            if (name == QStringLiteral("v233_list")) {
                payload = v233::mcp::ToolList(args);
            } else if (name == QStringLiteral("v233_info")) {
                payload = v233::mcp::ToolInfo(args);
            } else if (name == QStringLiteral("v233_render")) {
                payload = v233::mcp::ToolRender(args);
            } else if (name == QStringLiteral("v233_doctor")) {
                payload = v233::mcp::ToolDoctor(args);
            } else {
                Send(MakeError(id, -32601, QStringLiteral("未知工具：%1").arg(name)));
                continue;
            }
            Send(MakeResult(id, WrapToolResult(payload)));
        } else if (isNotification) {
            // 其他通知忽略
        } else {
            Send(MakeError(id, -32601, QStringLiteral("未知方法：%1").arg(method)));
        }
    }
    return 0;
}
