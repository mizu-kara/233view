// tools.cpp — MCP 只读工具实现
#include "tools.h"

#include <QBuffer>
#include <QJsonArray>
#include <QJsonObject>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QStandardPaths>

#include "image_loader.h"
#include "log.h"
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

    return QJsonObject{{QStringLiteral("ok"), true},
                       {QStringLiteral("decoders"), decoders},
                       {QStringLiteral("decoder_failures"), failures},
                       {QStringLiteral("allowed_roots"), roots},
                       {QStringLiteral("tools"),
                        QJsonArray{QStringLiteral("v233_list"), QStringLiteral("v233_info"),
                                   QStringLiteral("v233_render"),
                                   QStringLiteral("v233_doctor")}}};
}

}  // namespace mcp
}  // namespace v233
