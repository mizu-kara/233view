// image_loader.cpp — 看图器的文件加载入口
//
// 与缩略图扩展共用同一套解码器插件：先问注册表"谁能处理"，
// 没人认领才回落到 Qt 自带的图片格式（PNG/JPG/GIF/WebP…）。
//
// **这里没有格式知识**。加格式 = 往 decoders 目录丢一个 DLL。
#include <windows.h>

#include <mutex>
#include <vector>

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QString>

#include "image_loader.h"
#include "v233/decoder_registry.h"
#include "v233/image_wic.h"

namespace {

std::once_flag g_once;

QString ExeDirectory() {
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return QString();
    return QFileInfo(QString::fromWCharArray(path)).absolutePath();
}

void EnsureDecoders() {
    std::call_once(g_once, [] {
        const QString dir = ExeDirectory();
        v233::plugin::Initialize(dir.isEmpty() ? std::wstring()
                                               : (dir + QStringLiteral("/decoders")).toStdWString());
    });
}

// 嗅探只需要文件头部：插件拿到路径后会自己按需读，不必先把整个文件灌进内存
bool PeekFile(const QString& path, size_t want, std::vector<uint8_t>& out) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    out.resize(want);
    const qint64 got = f.read(reinterpret_cast<char*>(out.data()), static_cast<qint64>(want));
    out.resize(got < 0 ? 0 : static_cast<size_t>(got));
    return !out.empty();
}

// 插件返回 BGRA（预乘），正好是 QImage::Format_ARGB32_Premultiplied 的内存布局
QImage ToQImage(const v233_image& img) {
    if (!img.pixels || img.width == 0 || img.height == 0) return QImage();
    QImage out(static_cast<int>(img.width), static_cast<int>(img.height),
               QImage::Format_ARGB32_Premultiplied);
    if (out.isNull()) return QImage();
    const size_t rowBytes = static_cast<size_t>(img.width) * 4;
    for (uint32_t y = 0; y < img.height; ++y) {
        std::memcpy(out.scanLine(static_cast<int>(y)),
                    img.pixels + static_cast<size_t>(y) * img.stride, rowBytes);
    }
    return out;
}

void FillMeta(const v233_result& r, ImageMeta& meta) {
    meta.formatName = QString::fromLatin1(r.format);
    meta.colorMode = QString::fromLatin1(r.color_mode);
    meta.bitDepth = r.bit_depth;
    meta.layerCount = r.layer_count;
    meta.pageCount = r.page_count > 0 ? r.page_count : 1;
    meta.pageIndex = r.page_index;
    meta.isArtboardOverview = r.is_artboard_overview != 0;
    if (r.note[0]) meta.note = QString::fromUtf8(r.note);
}

bool LoadViaPlugin(const QString& path, int pageIndex, QImage& image, ImageMeta& meta,
                   QString& error, bool& handled, QString& nativeFormat, uint32_t targetLongest) {
    handled = false;

    std::vector<uint8_t> head;
    if (!PeekFile(path, 64 * 1024, head)) return false;

    nativeFormat = QString::fromLatin1(v233::plugin::NativeBitmapFormat(head.data(), head.size()));
    if (!nativeFormat.isEmpty()) return false;
    EnsureDecoders();

    const std::wstring widePath = path.toStdWString();
    const v233_decoder_v1* decoder =
        v233::plugin::PickForPath(widePath.c_str(), head.data(), head.size());
    if (!decoder) return false;  // 没插件认领 → 交给 Qt
    handled = true;

    v233::plugin::InvokeContext ctx;
    ctx.path = widePath;
    ctx.appDir = ExeDirectory().toStdWString();
    ctx.head = head.data();
    ctx.headSize = head.size();
    ctx.fileSize = static_cast<uint64_t>(QFileInfo(path).size());
    // -1 is the initial view. Only Illustrator interprets it as an overview.
    // Explicit index 0 must always reach the first page.
    ctx.page = pageIndex;
    ctx.targetLongest = targetLongest;

    v233_result result = v233::plugin::Invoke(decoder, ctx);

    // 只看头部不够时，把完整数据再给一次
    if (result.status == V233_ERR_NEED_MORE) {
        v233::plugin::Release(result);
        // 仅在数据确实增加时重试。与 Shell 端采用相同的整文件读取上限。
        constexpr uint64_t limit = 192ull << 20;
        if (ctx.fileSize <= ctx.headSize || ctx.fileSize > limit ||
            !PeekFile(path, static_cast<size_t>(ctx.fileSize), head) ||
            head.size() != ctx.fileSize) {
            error = QStringLiteral("无法提供解码器所需的完整文件数据");
            return false;
        }
        ctx.head = head.data();
        ctx.headSize = head.size();
        result = v233::plugin::Invoke(decoder, ctx);
    }

    if (result.status != V233_OK || !result.image.pixels) {
        error = result.error[0] ? QString::fromUtf8(result.error)
                                : QStringLiteral("无法解码该文件");
        v233::plugin::Release(result);
        return false;
    }

    image = ToQImage(result.image);
    FillMeta(result, meta);
    v233::plugin::Release(result);

    if (image.isNull()) {
        error = QStringLiteral("内存不足，无法生成图像");
        return false;
    }
    return true;
}

}  // namespace

bool LoadImageFile(const QString& path, int pageIndex, QImage& image, ImageMeta& meta,
                   QString& error, uint32_t targetLongest) {
    QElapsedTimer timer;
    timer.start();

    image = QImage();
    meta = ImageMeta{};
    error.clear();

    if (!QFileInfo::exists(path)) {
        error = QStringLiteral("文件不存在");
        return false;
    }

    bool handled = false;
    QString nativeFormat;
    const bool ok = LoadViaPlugin(path, pageIndex, image, meta, error, handled, nativeFormat, targetLongest);
    if (handled) {
        meta.loadMs = timer.elapsed();
        return ok;
    }

    // 插件没人认领：Qt 自带的位图格式
    QImageReader reader(path);
    if (!nativeFormat.isEmpty()) reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const QString suffix = nativeFormat.isEmpty() ? QFileInfo(path).suffix().toLower() : nativeFormat.toLower();
    // Ask for frame count before size(). With Qt 6.8.3's TIFF handler
    // querying size first can leave a multi-page file reporting one page.
    const bool pages = suffix != QStringLiteral("ico") && suffix != QStringLiteral("gif") &&
                       (suffix == QStringLiteral("tif") || suffix == QStringLiteral("tiff") ||
                        !reader.supportsAnimation());
    int pageCount = pages ? qMax(1, reader.imageCount()) : 1;
    bool canReadPage = true;
    if (pageIndex > 0 && pages)
        canReadPage = pageIndex < pageCount && reader.jumpToImage(pageIndex);
    const QSize size = reader.size();
    if (targetLongest > 0 && size.isValid() &&
        qMax(size.width(), size.height()) > static_cast<int>(targetLongest)) {
        // 胶片条等缩略用途：直接让 Qt 按目标尺寸解码，不要先解全图再缩
        QSize scaled = size;
        scaled.scale(static_cast<int>(targetLongest), static_cast<int>(targetLongest),
                     Qt::KeepAspectRatio);
        reader.setScaledSize(scaled);
    } else if (size.isValid() && size.width() > 0 && size.height() > 0) {
        const int kMaxDim = 16000;
        if (size.width() > kMaxDim || size.height() > kMaxDim) {
            QSize target = size;
            target.scale(kMaxDim, kMaxDim, Qt::KeepAspectRatio);
            reader.setScaledSize(target);
            meta.note = QStringLiteral("超大幅图已按 %1×%2 解码")
                            .arg(target.width())
                            .arg(target.height());
        }
    }
    // ICO 是一个"多尺寸容器"：reader 默认读第 1 帧，而 .ico 里第 1 帧几乎总是
    // 最小的 16×16（Windows 按尺寸升序存）。选面积最大的那帧，否则打开图标
    // 只能看到一粒芝麻。
    if (suffix == QStringLiteral("ico") && reader.imageCount() > 1) {
        int best = 0;
        qint64 bestArea = -1;
        for (int i = 0; i < reader.imageCount(); ++i) {
            QImageReader probe(path);
            probe.setDecideFormatFromContent(!nativeFormat.isEmpty());
            if (!probe.jumpToImage(i)) continue;
            const QSize s = probe.size();
            const qint64 area = qint64(s.width()) * s.height();
            if (area > bestArea) {
                bestArea = area;
                best = i;
            }
        }
        reader.jumpToImage(best);
        meta.note = QStringLiteral("图标含 %1 个尺寸，已选最大的 %2×%3")
                        .arg(reader.imageCount())
                        .arg(reader.size().width())
                        .arg(reader.size().height());
    }

    const bool readable = canReadPage && reader.canRead();
    if (readable) image = reader.read();
    if (image.isNull()) {
        // Qt 的 imageformats 插件对某些 TIFF 变体（JPEG-in-TIFF、罕见位深、
        // 部分 CMYK）会拒绝。WIC 是系统级解码器，覆盖面更广——兜底一次，
        // 别让用户看到"不支持的格式"。
        std::vector<uint8_t> raw;
        {
            QFile f(path);
            if (f.open(QIODevice::ReadOnly)) {
                const qint64 n = f.size();
                if (n > 0 && n <= (192LL << 20)) {
                    raw.resize(size_t(n));
                    if (f.read(reinterpret_cast<char*>(raw.data()), n) != n) raw.clear();
                }
            }
        }
        v233::Bitmap32 bmp;
        if (!raw.empty() && v233::DecodeToBgra(raw.data(), raw.size(), targetLongest, 0, bmp,
                                                 nullptr, qMax(0, pageIndex), &pageCount) &&
            bmp.width > 0 && bmp.height > 0) {
            image = QImage(reinterpret_cast<const uchar*>(bmp.pixels.data()), int(bmp.width),
                           int(bmp.height), int(bmp.width) * 4,
                           QImage::Format_ARGB32_Premultiplied);
            image = image.copy();  // 脱离 bmp 的缓冲区
            meta.note = QStringLiteral("Qt 解码器不支持，已改用系统 WIC 解码");
        }
    }
    if (image.isNull()) {
        error = (readable ? QStringLiteral("读取失败：%1") : QStringLiteral("不支持的格式：%1"))
                    .arg(reader.errorString());
        return false;
    }

    meta.formatName = QString::fromLatin1(reader.format()).toUpper();
    if (meta.formatName.isEmpty()) {
        meta.formatName = nativeFormat.isEmpty() ? QFileInfo(path).suffix().toUpper() : nativeFormat;
    }
    // ICO 的多个"帧"其实是同一图像的不同尺寸，不是页——按 1 页处理，
    // 否则界面会显示"1/6 页"让人以为能翻页
    meta.pageCount = pages ? pageCount : 1;
    meta.pageIndex = qBound(0, pageIndex, meta.pageCount - 1);
    meta.loadMs = timer.elapsed();
    return true;
}
