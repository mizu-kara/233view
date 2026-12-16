// tools.cpp — MCP 只读工具实现
#include "tools.h"

#include <QBuffer>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QStandardPaths>

#include "image_loader.h"
#include "log.h"
#include "open_with.h"
#include "mcp_control.h"
#include "agent_pipe.h"
#include "v233/decoder_registry.h"

#include <algorithm>

namespace v233 {
namespace mcp {
namespace {

// detail -> 目标长边（docs/11 §2.2）
int DetailToLongest(const QString& detail) {
    if (detail == QStringLiteral("thumb")) return 256;
    if (detail == QStringLiteral("overview") || detail.isEmpty()) return 1024;
    if (detail == QStringLiteral("normal")) return 2048;
    return 1024;  // fine / tile 在 V2.1 才切块，这里先按 overview
}

QJsonObject Error(const QString& code, const QString& message) {
    return QJsonObject{{QStringLiteral("ok"), false},
                       {QStringLiteral("code"), code},
                       {QStringLiteral("message"), message}};
}

QJsonObject WriteGate() {
    if (!mcpctl::Enabled()) {
        return Error(QStringLiteral("mcp_disabled"),
                     QStringLiteral("MCP 连接已在 233View 设置里关闭"));
    }
    if (!mcpctl::AllowWrite()) {
        return Error(QStringLiteral("settings_write_disabled"),
                     QStringLiteral("请先在 233View 的 AI / MCP 设置页打开"
                                    "「允许 AI 修改 233View 设置」"));
    }
    return QJsonObject{};
}

QString NormalizeExt(QString ext) {
    ext = ext.trimmed().toLower();
    if (!ext.isEmpty() && !ext.startsWith(QLatin1Char('.'))) ext.prepend(QLatin1Char('.'));
    return ext;
}

bool ParseExtList(const QString& raw, QStringList* out) {
    if (!out) return false;
    out->clear();
    for (const QString& part : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString ext = NormalizeExt(part);
        if (!ext.isEmpty() && !out->contains(ext)) out->push_back(ext);
    }
    return !out->isEmpty();
}

QString PathKey(const QString& p) {
    const QString canon = QFileInfo(p).canonicalFilePath();
    return (canon.isEmpty() ? QDir::cleanPath(p) : canon).toLower();
}

QJsonObject CurrentEditorJson(const QString& ext) {
    const openwith::Editor ed = openwith::FindFast(ext);
    const QString override = openwith::UserOverride(ext);
    return QJsonObject{
        {QStringLiteral("ext"), ext},
        {QStringLiteral("source"), override.isEmpty() ? QStringLiteral("auto")
                                                       : QStringLiteral("user")},
        {QStringLiteral("display_name"), ed.displayName},
        {QStringLiteral("exe_path"), QDir::toNativeSeparators(ed.exePath)},
        {QStringLiteral("override"), QDir::toNativeSeparators(override)}};
}

QJsonArray CandidatesJson(const QVector<openwith::EditorCandidate>& cands) {
    QJsonArray arr;
    for (const openwith::EditorCandidate& c : cands) {
        arr.append(QJsonObject{
            {QStringLiteral("exe_path"), c.exePath},
            {QStringLiteral("display_name"), c.displayName},
            {QStringLiteral("version"), c.version},
            {QStringLiteral("source"), c.source},
            {QStringLiteral("exists"), c.exists},
            {QStringLiteral("recommended"), c.recommended}});
    }
    return arr;
}

}  // namespace

QStringList AllowedRoots() {
    QStringList roots;
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    for (const char* sub : {"Pictures", "Desktop", "Downloads", "Documents"}) {
        const QString p = home + QLatin1Char('/') + QString::fromLatin1(sub);
        if (QDir(p).exists()) roots << QDir(p).absolutePath();
    }
    if (roots.isEmpty() && !home.isEmpty()) roots << QDir(home).absolutePath();
    return roots;
}

bool IsPathAllowed(const QString& path) {
    if (path.isEmpty()) return false;
    const QString abs = QDir::cleanPath(QFileInfo(path).absoluteFilePath()).toLower();
    for (const QString& root : AllowedRoots()) {
        const QString r = QDir::cleanPath(root).toLower();
        if (abs == r || abs.startsWith(r + QLatin1Char('/'))) return true;
    }
    return false;
}

QString SandboxError(const QString& path) {
    return QStringLiteral("路径不在白名单内：%1（允许：%2）")
        .arg(path, AllowedRoots().join(QStringLiteral(", ")));
}

QJsonObject ToolList(const QJsonObject& args) {
    const QString dir = args.value(QStringLiteral("dir")).toString();
    if (dir.isEmpty()) return Error(QStringLiteral("bad_args"), QStringLiteral("缺少 dir"));
    if (!IsPathAllowed(dir)) {
        return Error(QStringLiteral("path_not_allowed"), SandboxError(dir));
    }
    const QDir d(dir);
    if (!d.exists()) {
        return Error(QStringLiteral("not_found"), QStringLiteral("目录不存在：%1").arg(dir));
    }
    const bool recursive = args.value(QStringLiteral("recursive")).toBool(false);
    const QString extFilter = args.value(QStringLiteral("ext")).toString().toLower();
    const int limit = qBound(1, args.value(QStringLiteral("limit")).toInt(500), 5000);

    QStringList exts;
    if (!extFilter.isEmpty()) {
        for (const QString& e : extFilter.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            QString t = e.trimmed().toLower();
            if (!t.startsWith(QLatin1Char('.'))) t.prepend(QLatin1Char('.'));
            exts << t;
        }
    }

    QJsonArray files;
    QDirIterator it(dir, recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
    while (it.hasNext() && files.size() < limit) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        if (!fi.isFile()) continue;
        if (!exts.isEmpty() &&
            !exts.contains(QLatin1Char('.') + fi.suffix().toLower())) {
            continue;
        }
        files.append(QJsonObject{
            {QStringLiteral("path"), QDir::toNativeSeparators(fi.absoluteFilePath())},
            {QStringLiteral("name"), fi.fileName()},
            {QStringLiteral("ext"), QLatin1Char('.') + fi.suffix().toLower()},
            {QStringLiteral("size"), static_cast<double>(fi.size())},
            {QStringLiteral("mtime"), fi.lastModified().toString(Qt::ISODate)}});
    }
    return QJsonObject{{QStringLiteral("ok"), true},
                       {QStringLiteral("dir"), QDir::toNativeSeparators(d.absolutePath())},
                       {QStringLiteral("count"), files.size()},
                       {QStringLiteral("files"), files}};
}

QJsonObject ToolInfo(const QJsonObject& args) {
    const QString path = args.value(QStringLiteral("path")).toString();
    if (path.isEmpty()) return Error(QStringLiteral("bad_args"), QStringLiteral("缺少 path"));
    if (!IsPathAllowed(path)) {
        return Error(QStringLiteral("path_not_allowed"), SandboxError(path));
    }
    const QFileInfo fi(path);
    if (!fi.exists()) {
        return Error(QStringLiteral("not_found"), QStringLiteral("文件不存在：%1").arg(path));
    }

    QJsonObject out{{QStringLiteral("ok"), true},
                    {QStringLiteral("path"), QDir::toNativeSeparators(fi.absoluteFilePath())},
                    {QStringLiteral("name"), fi.fileName()},
                    {QStringLiteral("ext"), QLatin1Char('.') + fi.suffix().toLower()},
                    {QStringLiteral("size"), static_cast<double>(fi.size())},
                    {QStringLiteral("mtime"), fi.lastModified().toString(Qt::ISODate)}};

    // 元数据：用小尺寸解码即可拿到 formatName / colorMode / layerCount 等
    QImage img;
    ImageMeta meta;
    QString err;
    const bool ok = LoadImageFile(path, 0, img, meta, err, 512);
    out.insert(QStringLiteral("decodable"), ok);
    if (!ok) {
        out.insert(QStringLiteral("error"), err);
        return out;
    }
    out.insert(QStringLiteral("format"), meta.formatName);
    out.insert(QStringLiteral("color_mode"), meta.colorMode);
    out.insert(QStringLiteral("bit_depth"), meta.bitDepth);
    out.insert(QStringLiteral("layers"), meta.layerCount);
    out.insert(QStringLiteral("pages"), meta.pageCount);
    out.insert(QStringLiteral("alpha"), meta.hasAlpha);
    out.insert(QStringLiteral("width"), img.width());
    out.insert(QStringLiteral("height"), img.height());
    if (!meta.note.isEmpty()) out.insert(QStringLiteral("note"), meta.note);

    // stats：采样算 flat_ratio / 主色，让 agent 不必先读图就能判断
    if (args.value(QStringLiteral("stats")).toBool(false) && !img.isNull()) {
        const QImage small = img.scaled(64, 64, Qt::KeepAspectRatio, Qt::FastTransformation);
        QHash<QRgb, int> hist;
        int opaque = 0;
        for (int y = 0; y < small.height(); ++y) {
            for (int x = 0; x < small.width(); ++x) {
                const QRgb px = small.pixel(x, y);
                if (qAlpha(px) < 8) continue;
                ++opaque;
                ++hist[qRgb(qRed(px) / 24 * 24, qGreen(px) / 24 * 24, qBlue(px) / 24 * 24)];
            }
        }
        double flat = 0.0;
        if (opaque > 0) {
            int top = 0;
            for (auto v : hist) top = qMax(top, v);
            flat = double(top) / double(opaque);
        }
        QJsonArray colors;
        QList<QPair<int, QRgb>> sorted;
        for (auto it = hist.begin(); it != hist.end(); ++it) sorted.append({it.value(), it.key()});
        std::sort(sorted.begin(), sorted.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        for (int i = 0; i < qMin(5, sorted.size()); ++i) {
            colors.append(QStringLiteral("#%1")
                              .arg(QString::number(sorted[i].second, 16).rightJustified(6, '0')));
        }
        out.insert(QStringLiteral("flat_ratio"), flat);
        out.insert(QStringLiteral("dominant_colors"), colors);
    }
    return out;
}

QJsonObject ToolRender(const QJsonObject& args) {
    const QString path = args.value(QStringLiteral("path")).toString();
    if (path.isEmpty()) return Error(QStringLiteral("bad_args"), QStringLiteral("缺少 path"));
    if (!IsPathAllowed(path)) {
        return Error(QStringLiteral("path_not_allowed"), SandboxError(path));
    }
    const int page = args.value(QStringLiteral("page")).toInt(0);
    const int longest = DetailToLongest(args.value(QStringLiteral("detail")).toString());
    const QString fmt = args.value(QStringLiteral("image_format")).toString().toLower();

    QImage img;
    ImageMeta meta;
    QString err;
    if (!LoadImageFile(path, page, img, meta, err)) {
        return Error(QStringLiteral("decode_failed"), err);
    }
    if (img.isNull()) {
        return Error(QStringLiteral("decode_failed"), QStringLiteral("解码结果为空"));
    }

    // 超过目标长边就缩放（agent 端拿到的是缩略图，不是原图）
    const int cur = qMax(img.width(), img.height());
    if (longest > 0 && cur > longest) {
        img = img.scaled(longest, longest, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    const bool asJpeg = (fmt == QStringLiteral("jpeg") || fmt == QStringLiteral("jpg"));
    if (!img.save(&buf, asJpeg ? "JPEG" : "PNG", asJpeg ? 85 : -1)) {
        return Error(QStringLiteral("encode_failed"),
                     QStringLiteral("图像编码失败（%1）").arg(asJpeg ? "JPEG" : "PNG"));
    }
    buf.close();

    QJsonObject out{{QStringLiteral("ok"), true},
                    {QStringLiteral("path"), QDir::toNativeSeparators(path)},
                    {QStringLiteral("mime"),
                     asJpeg ? QStringLiteral("image/jpeg") : QStringLiteral("image/png")},
                    {QStringLiteral("width"), img.width()},
                    {QStringLiteral("height"), img.height()},
                    {QStringLiteral("bytes"), bytes.size()},
                    {QStringLiteral("format"), meta.formatName},
                    {QStringLiteral("color_mode"), meta.colorMode},
                    {QStringLiteral("pages"), meta.pageCount},
                    {QStringLiteral("page"), meta.pageIndex},
                    {QStringLiteral("base64"), QString::fromLatin1(bytes.toBase64())}};
    // 降级必须显式告知 agent，否则它会拿低清图下结论（docs/11 §4.1）
    const bool degraded = !meta.note.isEmpty();
    out.insert(QStringLiteral("degraded"), degraded);
    if (degraded) out.insert(QStringLiteral("degraded_reason"), meta.note);
    return out;
}

QJsonObject ToolDoctor(const QJsonObject&) {
    QJsonArray decoders;
    const auto& all = plugin::All();
    for (const auto& d : all) {
        decoders.append(QJsonObject{
            {QStringLiteral("id"), QString::fromUtf8(d.api->id ? d.api->id : "")},
            {QStringLiteral("name"), QString::fromUtf8(d.api->display_name ? d.api->display_name : "")},
            {QStringLiteral("extensions"), QString::fromUtf8(d.api->extensions ? d.api->extensions : "")}});
    }
    QJsonArray failures;
    for (const auto& f : plugin::Failures()) {
        failures.append(QString::fromStdWString(f));
    }
    QJsonArray roots;
    for (const QString& r : AllowedRoots()) roots.append(QDir::toNativeSeparators(r));

    const QJsonObject settings{
        {QStringLiteral("enabled"), mcpctl::Enabled()},
        {QStringLiteral("allow_write"), mcpctl::AllowWrite()},
        {QStringLiteral("revision"), mcpctl::Revision()}};
    return QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("decoders"), decoders},
        {QStringLiteral("decoder_failures"), failures},
        {QStringLiteral("allowed_roots"), roots},
        {QStringLiteral("settings"), settings},
        {QStringLiteral("viewer_connected"), agentpipe::ViewerConnected()},
        {QStringLiteral("tools"),
         QJsonArray{QStringLiteral("v233_list"), QStringLiteral("v233_info"),
                    QStringLiteral("v233_render"), QStringLiteral("v233_doctor"),
                    QStringLiteral("v233_get_settings"), QStringLiteral("v233_list_editors"),
                    QStringLiteral("v233_set_open_with"), QStringLiteral("v233_reset_open_with"),
                    QStringLiteral("v233_set_setting"), QStringLiteral("v233_undo_last_setting")}}};
}

QJsonObject ToolGetSettings(const QJsonObject&) {
    QJsonObject openWith;
    for (const QString& ext : openwith::SupportedExtensions()) {
        openWith.insert(ext, CurrentEditorJson(ext));
    }
    QJsonArray writable;
    for (const QString& k : mcpctl::WritableKeys()) writable.append(k);
    const QString cap = mcpctl::ReadSetting(QStringLiteral("cache_cap_mb"));
    const QJsonObject out{
        {QStringLiteral("ok"), true},
        {QStringLiteral("revision"), mcpctl::Revision()},
        {QStringLiteral("enabled"), mcpctl::Enabled()},
        {QStringLiteral("allow_write"), mcpctl::AllowWrite()},
        {QStringLiteral("theme"), mcpctl::ReadSetting(QStringLiteral("theme"))},
        {QStringLiteral("language"), mcpctl::ReadSetting(QStringLiteral("language"))},
        {QStringLiteral("cache_cap_mb"), cap.toInt()},
        {QStringLiteral("writable_keys"), writable},
        {QStringLiteral("open_with"), openWith},
        {QStringLiteral("history_count"), static_cast<int>(mcpctl::History().size())}};
    return out;
}

QJsonObject ToolListEditors(const QJsonObject& args) {
    QString raw = args.value(QStringLiteral("ext")).toString();
    if (raw.isEmpty()) return Error(QStringLiteral("bad_args"), QStringLiteral("缺少 ext"));
    const QString ext = NormalizeExt(raw);
    const QStringList supported = openwith::SupportedExtensions();
    if (!supported.contains(ext, Qt::CaseInsensitive)) {
        QJsonObject err = Error(QStringLiteral("ext_unsupported"),
                                QStringLiteral("这个格式不支持用编辑器打开：%1").arg(ext));
        QJsonArray arr;
        for (const QString& s : supported) arr.append(s);
        err.insert(QStringLiteral("supported"), arr);
        return err;
    }
    const QVector<openwith::EditorCandidate> cands = openwith::CandidatesDetailed(ext);
    return QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("ext"), ext},
        {QStringLiteral("current"), CurrentEditorJson(ext)},
        {QStringLiteral("candidates"), CandidatesJson(cands)}};
}

QJsonObject ToolSetOpenWith(const QJsonObject& args) {
    const QJsonObject gate = WriteGate();
    if (!gate.isEmpty()) return gate;

    QStringList exts;
    if (!ParseExtList(args.value(QStringLiteral("ext")).toString(), &exts)) {
        return Error(QStringLiteral("bad_args"),
                     QStringLiteral("缺少 ext，例如 \".psd\" 或 \".psd,.psb\""));
    }
    const QString exeArg = QDir::toNativeSeparators(args.value(QStringLiteral("exe_path")).toString().trimmed());
    if (exeArg.isEmpty()) return Error(QStringLiteral("bad_args"), QStringLiteral("缺少 exe_path"));
    const bool confirm = args.value(QStringLiteral("confirm")).toBool(false);
    const QString wantKey = PathKey(exeArg);
    const QStringList supported = openwith::SupportedExtensions();

    struct Plan {
        QString ext;
        QString oldOverride;
        QString oldExe;
        QString oldDisplay;
        QString oldSource;
        QString newExe;
        QString newDisplay;
    };
    QVector<Plan> plans;
    for (const QString& ext : exts) {
        if (!supported.contains(ext, Qt::CaseInsensitive)) {
            QJsonObject err = Error(QStringLiteral("ext_unsupported"),
                                    QStringLiteral("这个格式不支持用编辑器打开：%1").arg(ext));
            QJsonArray arr;
            for (const QString& s : supported) arr.append(s);
            err.insert(QStringLiteral("supported"), arr);
            return err;
        }
        const QVector<openwith::EditorCandidate> cands = openwith::CandidatesDetailed(ext);
        const openwith::EditorCandidate* hit = nullptr;
        for (const auto& c : cands) {
            if (PathKey(c.exePath) == wantKey) {
                hit = &c;
                break;
            }
        }
        if (!hit) {
            QJsonObject err = Error(
                QStringLiteral("not_a_candidate"),
                QStringLiteral("这个程序不在 %1 的候选里。请从 candidates 里选一个 exe_path。").arg(ext));
            err.insert(QStringLiteral("ext"), ext);
            err.insert(QStringLiteral("candidates"), CandidatesJson(cands));
            return err;
        }
        const openwith::Editor ed = openwith::Find(ext);
        const QString oldOverride = openwith::UserOverride(ext);
        plans.push_back({ext, oldOverride, QDir::toNativeSeparators(ed.exePath), ed.displayName,
                         oldOverride.isEmpty() ? QStringLiteral("auto") : QStringLiteral("user"),
                         QDir::toNativeSeparators(hit->exePath), hit->displayName});
    }

    auto buildAfter = [](const Plan& p) {
        return QJsonObject{{QStringLiteral("ext"), p.ext},
                           {QStringLiteral("source"), QStringLiteral("user")},
                           {QStringLiteral("display_name"), p.newDisplay},
                           {QStringLiteral("exe_path"), p.newExe}};
    };
    auto buildBefore = [](const Plan& p) {
        return QJsonObject{{QStringLiteral("ext"), p.ext},
                           {QStringLiteral("source"), p.oldSource},
                           {QStringLiteral("display_name"), p.oldDisplay},
                           {QStringLiteral("exe_path"), p.oldExe}};
    };
    QJsonArray changesPreview;
    for (const Plan& p : plans) {
        changesPreview.append(QJsonObject{
            {QStringLiteral("ext"), p.ext},
            {QStringLiteral("key"), mcpctl::OpenWithKey(p.ext)},
            {QStringLiteral("before"), buildBefore(p)},
            {QStringLiteral("after"), buildAfter(p)}});
    }

    if (!confirm) {
        return QJsonObject{
            {QStringLiteral("ok"), true},
            {QStringLiteral("dry_run"), true},
            {QStringLiteral("needs_confirm"), true},
            {QStringLiteral("changes"), changesPreview},
            {QStringLiteral("message"),
             QStringLiteral("这会修改 settings.ini 的 open/<ext>，只影响 233View 的「用…打开」。"
                            "确认后请带 confirm=true 再调用。")}};
    }

    QVector<mcpctl::Change> histChanges;
    QStringList keys;
    QStringList summaryParts;
    for (const Plan& p : plans) {
        openwith::SetUserOverride(p.ext, p.newExe);
        histChanges.push_back({mcpctl::OpenWithKey(p.ext), p.oldOverride, p.newExe});
        keys << mcpctl::OpenWithKey(p.ext);
        summaryParts << QStringLiteral("%1 打开方式 %2 → %3")
                            .arg(p.ext, p.oldDisplay, p.newDisplay);
    }
    mcpctl::HistoryEntry entry;
    entry.time = QDateTime::currentDateTime().toString(Qt::ISODate);
    entry.tool = QStringLiteral("v233_set_open_with");
    entry.summary = summaryParts.join(QStringLiteral("；"));
    entry.changes = histChanges;
    mcpctl::RecordHistory(entry);
    const int rev = mcpctl::BumpRevision();
    agentpipe::NotifySettingsChanged(keys);
    return QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("dry_run"), false},
        {QStringLiteral("applied"), true},
        {QStringLiteral("revision"), rev},
        {QStringLiteral("changes"), changesPreview},
        {QStringLiteral("message"), QStringLiteral("已保存")}};
}

QJsonObject ToolResetOpenWith(const QJsonObject& args) {
    const QJsonObject gate = WriteGate();
    if (!gate.isEmpty()) return gate;
    QStringList exts;
    if (!ParseExtList(args.value(QStringLiteral("ext")).toString(), &exts)) {
        return Error(QStringLiteral("bad_args"), QStringLiteral("缺少 ext"));
    }
    const bool confirm = args.value(QStringLiteral("confirm")).toBool(false);
    const QStringList supported = openwith::SupportedExtensions();

    struct Plan {
        QString ext;
        QString oldOverride;
        QString oldDisplay;
    };
    QVector<Plan> plans;
    for (const QString& ext : exts) {
        if (!supported.contains(ext, Qt::CaseInsensitive)) {
            QJsonObject err = Error(QStringLiteral("ext_unsupported"),
                                    QStringLiteral("这个格式不支持用编辑器打开：%1").arg(ext));
            QJsonArray arr;
            for (const QString& s : supported) arr.append(s);
            err.insert(QStringLiteral("supported"), arr);
            return err;
        }
        const QString oldOverride = openwith::UserOverride(ext);
        if (oldOverride.isEmpty()) continue;
        plans.push_back({ext, oldOverride, openwith::Find(ext).displayName});
    }
    if (plans.isEmpty()) {
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("dry_run"), !confirm},
                           {QStringLiteral("applied"), false},
                           {QStringLiteral("message"), QStringLiteral("这些格式本来就是自动选择")}};
    }
    QJsonArray changesPreview;
    for (const Plan& p : plans) {
        changesPreview.append(QJsonObject{
            {QStringLiteral("ext"), p.ext},
            {QStringLiteral("key"), mcpctl::OpenWithKey(p.ext)},
            {QStringLiteral("before"),
             QJsonObject{{QStringLiteral("source"), QStringLiteral("user")},
                         {QStringLiteral("display_name"), p.oldDisplay},
                         {QStringLiteral("exe_path"), QDir::toNativeSeparators(p.oldOverride)}}},
            {QStringLiteral("after"),
             QJsonObject{{QStringLiteral("source"), QStringLiteral("auto")},
                         {QStringLiteral("display_name"), QStringLiteral("自动探测")},
                         {QStringLiteral("exe_path"), QString()}}}});
    }
    if (!confirm) {
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("dry_run"), true},
                           {QStringLiteral("needs_confirm"), true},
                           {QStringLiteral("changes"), changesPreview},
                           {QStringLiteral("message"),
                            QStringLiteral("确认后会清除这些格式的手动指定，恢复自动探测。")}};
    }
    QVector<mcpctl::Change> histChanges;
    QStringList keys;
    QStringList summaryParts;
    for (const Plan& p : plans) {
        openwith::ClearUserOverride(p.ext);
        histChanges.push_back({mcpctl::OpenWithKey(p.ext), p.oldOverride, QString()});
        keys << mcpctl::OpenWithKey(p.ext);
        summaryParts << QStringLiteral("%1 打开方式 → 自动探测").arg(p.ext);
    }
    mcpctl::HistoryEntry entry;
    entry.time = QDateTime::currentDateTime().toString(Qt::ISODate);
    entry.tool = QStringLiteral("v233_reset_open_with");
    entry.summary = summaryParts.join(QStringLiteral("；"));
    entry.changes = histChanges;
    mcpctl::RecordHistory(entry);
    const int rev = mcpctl::BumpRevision();
    agentpipe::NotifySettingsChanged(keys);
    return QJsonObject{{QStringLiteral("ok"), true},
                       {QStringLiteral("dry_run"), false},
                       {QStringLiteral("applied"), true},
                       {QStringLiteral("revision"), rev},
                       {QStringLiteral("changes"), changesPreview}};
}

QJsonObject ToolSetSetting(const QJsonObject& args) {
    const QJsonObject gate = WriteGate();
    if (!gate.isEmpty()) return gate;
    const QString key = args.value(QStringLiteral("key")).toString();
    const QJsonValue raw = args.value(QStringLiteral("value"));
    QString value;
    if (raw.isString()) value = raw.toString();
    else if (raw.isDouble()) value = QString::number(raw.toInt());
    if (key.isEmpty() || value.isEmpty()) {
        return Error(QStringLiteral("bad_args"), QStringLiteral("需要 key 与 value"));
    }
    if (!mcpctl::IsWritableKey(key)) {
        QJsonObject err = Error(QStringLiteral("setting_not_writable"),
                                QStringLiteral("这个设置项不允许 AI 修改：%1").arg(key));
        QJsonArray arr;
        for (const QString& k : mcpctl::WritableKeys()) arr.append(k);
        err.insert(QStringLiteral("writable_keys"), arr);
        return err;
    }
    QString allowed;
    if (!mcpctl::ValidateSetting(key, value, &allowed)) {
        QJsonObject err = Error(QStringLiteral("invalid_value"),
                                QStringLiteral("值不合法：%1。允许：%2").arg(value, allowed));
        err.insert(QStringLiteral("allowed"), allowed);
        return err;
    }
    bool ok = false;
    const QString before = mcpctl::ReadSetting(key, &ok);
    if (before == value) {
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("dry_run"), false},
                           {QStringLiteral("applied"), false},
                           {QStringLiteral("message"), QStringLiteral("已经是这个值")}};
    }
    if (!args.value(QStringLiteral("confirm")).toBool(false)) {
        return QJsonObject{
            {QStringLiteral("ok"), true},
            {QStringLiteral("dry_run"), true},
            {QStringLiteral("needs_confirm"), true},
            {QStringLiteral("key"), key},
            {QStringLiteral("before"), before},
            {QStringLiteral("after"), value},
            {QStringLiteral("message"),
             QStringLiteral("确认后会修改 233View 设置 %1：%2 → %3。带 confirm=true 再调用。")
                 .arg(key, before, value)}};
    }
    QString err;
    if (!mcpctl::WriteSetting(key, value, &err)) {
        return Error(QStringLiteral("write_failed"), err);
    }
    const QString iniKey = mcpctl::IniKeyFor(key);
    mcpctl::HistoryEntry entry;
    entry.time = QDateTime::currentDateTime().toString(Qt::ISODate);
    entry.tool = QStringLiteral("v233_set_setting");
    entry.summary = QStringLiteral("%1：%2 → %3").arg(key, before, value);
    entry.changes = {{iniKey, before, value}};
    mcpctl::RecordHistory(entry);
    const int rev = mcpctl::BumpRevision();
    agentpipe::NotifySettingsChanged({iniKey});
    return QJsonObject{{QStringLiteral("ok"), true},
                       {QStringLiteral("dry_run"), false},
                       {QStringLiteral("applied"), true},
                       {QStringLiteral("revision"), rev},
                       {QStringLiteral("key"), key},
                       {QStringLiteral("before"), before},
                       {QStringLiteral("after"), value}};
}

QJsonObject ToolUndoLastSetting(const QJsonObject& args) {
    const QJsonObject gate = WriteGate();
    if (!gate.isEmpty()) return gate;
    const QVector<mcpctl::HistoryEntry> entries = mcpctl::History();
    if (entries.isEmpty()) {
        return Error(QStringLiteral("undo_empty"), QStringLiteral("没有可撤销的改动"));
    }
    const mcpctl::HistoryEntry& last = entries.last();
    if (!args.value(QStringLiteral("confirm")).toBool(false)) {
        return QJsonObject{{QStringLiteral("ok"), true},
                           {QStringLiteral("dry_run"), true},
                           {QStringLiteral("needs_confirm"), true},
                           {QStringLiteral("last_summary"), last.summary},
                           {QStringLiteral("last_time"), last.time},
                           {QStringLiteral("tool"), last.tool},
                           {QStringLiteral("message"),
                            QStringLiteral("撤销会恢复上一次改动：%1。带 confirm=true 再调用。")
                                .arg(last.summary)}};
    }
    QString summary;
    QString err;
    if (!mcpctl::UndoLast(&summary, &err)) {
        return Error(QStringLiteral("undo_empty"), err);
    }
    agentpipe::NotifySettingsChanged({QStringLiteral("undo")});
    return QJsonObject{{QStringLiteral("ok"), true},
                       {QStringLiteral("dry_run"), false},
                       {QStringLiteral("applied"), true},
                       {QStringLiteral("summary"), summary},
                       {QStringLiteral("revision"), mcpctl::Revision()}};
}

}  // namespace mcp
}  // namespace v233
