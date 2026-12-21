// thumb_provider.cpp — 233View 缩略图处理器（Shell 扩展）
//
// 宿主职责仅此三件：
//   1. 把文件数据准备好（有路径就给路径，只有 IStream 就落到内存）
//   2. 问解码器注册表"谁能处理"，把活派给插件
//   3. 把插件返回的 BGRA 转成 HBITMAP
//
// **这里没有任何格式知识**。加格式 = 往 decoders\ 丢一个 DLL，不用改本文件。
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>  // GDI+ 需要 IStream

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include <string_view>

// GDI+ 的头文件直接用 min/max 宏，而我们定义了 NOMINMAX。
// 在包含之前把 std 版本引到全局，否则会报一堆"缺少类型说明符"。
using std::max;
using std::min;
#include <gdiplus.h>
#include <shlwapi.h>
#include <thumbcache.h>

#include "v233/decoder_registry.h"
#include "v233/image_wic.h"
#include "package_logo_match.h"
#include "../app/ui/tokens.h"

#include <cstdarg>
namespace {
}  // namespace

namespace {

const CLSID CLSID_233Thumb = {0x7F3B2C91, 0x6E4D, 0x4A85, {0x9C, 0x1E, 0x2B, 0x8D, 0x5F, 0x70, 0xA3, 0xC4}};

const wchar_t kProviderName[] = L"233View Thumbnail Provider";

std::atomic<long> g_lockCount{0};
HMODULE g_module = nullptr;
std::once_flag g_decoderOnce;

std::wstring ModuleDirectory() {
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(g_module, path, MAX_PATH)) return L"";
    std::wstring s(path);
    const size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : s.substr(0, pos);
}

// 插件住在宿主目录下的 decoders 子目录里
void EnsureDecoders() {
    std::call_once(g_decoderOnce, [] {
        const std::wstring dir = ModuleDirectory();
        v233::plugin::Initialize(dir.empty() ? L"" : dir + L"\\decoders");
    });
}

bool PeekFile(const std::wstring& path, size_t n, std::vector<uint8_t>& out) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    out.resize(n);
    DWORD got = 0;
    const BOOL ok = ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(file);
    out.resize(ok ? got : 0);
    return ok && got > 0;
}

// ---------------------------------------------------------------- 格式角标
//
// 按 docs/04-路线图 §8 的规范画进缩略图：右下角、圆角块、格式缩写。
// 只在 cx >= 40（中图标 48 起）时画 —— 更小的尺寸画出来是糊点。
// 系统自带的类型角标要靠 ShowTypeOverlay=0 关掉，否则会和这个叠在一起。

namespace {

bool g_gdiplusReady = false;
ULONG_PTR g_gdiplusToken = 0;
std::once_flag g_gdiplusOnce;

void EnsureGdiplus() {
    std::call_once(g_gdiplusOnce, [] {
        Gdiplus::GdiplusStartupInput input;
        g_gdiplusReady = (Gdiplus::GdiplusStartup(&g_gdiplusToken, &input, nullptr) ==
                          Gdiplus::Ok);
    });
}

// 优先匹配格式全名，旧色板缺少 PSD 时兼容 PS。
const v233::ui::badge::FormatStyle* BadgeStyle(const char* format) {
    if (!format || !*format) return nullptr;
    for (const auto& f : v233::ui::badge::kFormats) {
        if (std::strcmp(f.text, format) == 0) return &f;
    }
    // 兼容旧映射：插件给的是 "PSD" 而表里只有 "PS" 的情况
    if (std::strcmp(format, "PSD") == 0) {
        for (const auto& f : v233::ui::badge::kFormats) {
            if (std::strcmp(f.text, "PS") == 0) return &f;
        }
    }
    return nullptr;
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius) {
    const float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

}  // namespace

// Shell can request AppX icons through the PNG thumbnail handler. The request
// role is determined separately; hashes constrain that exception to known
// indexed assets instead of classifying arbitrary package images by location.
// The index is refreshed after Windows app installs/updates. Keep a cached
// snapshot, but reload it when the on-disk file changes so a long-lived
// Explorer dllhost does not keep matching against yesterday's packages.
std::shared_ptr<const std::string> PackageLogoIndex() {
    static std::mutex mutex;
    static std::shared_ptr<const std::string> cached;
    static FILETIME cachedTime{};
    static uint64_t cachedSize = UINT64_MAX;

    const std::wstring path = ModuleDirectory() + L"\\package-logos.sha256";
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    const bool exists =
        GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr) != 0;
    std::lock_guard<std::mutex> lock(mutex);
    if (!exists) {
        cached.reset();
        cachedSize = UINT64_MAX;
        return std::make_shared<const std::string>();
    }
    const uint64_t size =
        (static_cast<uint64_t>(attr.nFileSizeHigh) << 32) | attr.nFileSizeLow;
    if (cached && size == cachedSize &&
        CompareFileTime(&cachedTime, &attr.ftLastWriteTime) == 0) {
        return cached;
    }
    std::vector<uint8_t> bytes;
    if (!PeekFile(path, 4u << 20, bytes)) {
        // A transient read failure should not discard a previously valid
        // snapshot; the next thumbnail request will retry the reload.
        return cached ? cached : std::make_shared<const std::string>();
    }
    auto next = std::make_shared<const std::string>(bytes.begin(), bytes.end());
    cached = next;
    cachedSize = size;
    cachedTime = attr.ftLastWriteTime;
    return next;
}

bool IsNoBadgeFormat(const char* format) {
    return format && _stricmp(format, "ICO") == 0;
}

// 角标高度只由「请求档位」决定，同一档位下所有宽高比、所有格式完全一致。
// 48→16 / 96→24 / 128→32 / 256→40 / 384→48。
int BadgeHeightForSlot(uint32_t cx) {
    using namespace v233::ui::badge;
    const int h = static_cast<int>(std::lround(static_cast<double>(cx) * sizeRatio));
    return std::clamp(h, sizeMin, sizeMax);
}

// 在已经铺好原图的方形画布上画角标。
// 长标签（TIFF/HEIC/WEBP/AVIF）按文字宽度加宽成胶囊，而不是把字号压到看不清；
// 放不下就整块隐藏，绝不裁切。
bool DrawBadge(Gdiplus::Graphics& g, int canvasW, int canvasH, const char* format, uint32_t cx) {
    if (cx < 40) return false;  // 小图标不画
    if (!format || !*format || IsNoBadgeFormat(format)) return false;
    const auto* style = BadgeStyle(format);
    if (!style) return false;

    using namespace v233::ui::badge;

    const int bodyH = BadgeHeightForSlot(cx);
    const int margin = (std::max)(2, static_cast<int>(std::lround(bodyH * paddingRatio)));
    const int strokeW =
        (std::max)(1, (std::min)(5, static_cast<int>(std::lround(bodyH * outerStrokeRatio))));
    const int textPad = (std::max)(3, static_cast<int>(std::lround(bodyH * 0.28)));

    const int maxBodyW = canvasW - margin * 2 - strokeW * 2;
    const int maxBodyH = canvasH - margin * 2 - strokeW * 2;
    if (maxBodyW <= 0 || maxBodyH <= 0 || bodyH > maxBodyH) return false;

    WCHAR wide[16]{};
    int n = 0;
    for (; n < 15 && style->text[n]; ++n) {
        wide[n] = static_cast<WCHAR>(style->text[n]);
    }
    if (n == 0) return false;

    Gdiplus::FontFamily family(L"Segoe UI");
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    // 必须禁换行：否则 3 个字符的标签（PDF/SVG）会被折成两行
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsNoClip);

    // 字号有下限（9px）：再小就是糊点。放不下就隐藏整个角标。
    int fontPx = (std::max)(9, static_cast<int>(std::lround(bodyH * fontRatio)));
    int bodyW = bodyH;
    for (;;) {
        Gdiplus::Font probe(&family, static_cast<Gdiplus::REAL>(fontPx), Gdiplus::FontStyleBold,
                            Gdiplus::UnitPixel);
        Gdiplus::RectF measured{};
        g.MeasureString(wide, -1, &probe, Gdiplus::PointF(0.0f, 0.0f), &fmt, &measured);
        const int textW = static_cast<int>(std::ceil(measured.Width));
        bodyW = (std::max)(bodyH, textW + textPad * 2);
        if (bodyW <= maxBodyW) break;
        if (fontPx <= 9) return false;
        --fontPx;
    }

    const int tileW = bodyW + strokeW * 2;
    const int tileH = bodyH + strokeW * 2;
    const int x = canvasW - margin - tileW;
    const int y = canvasH - margin - tileH;
    if (x < 0 || y < 0) return false;

    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);

    const float radius = static_cast<float>(bodyH * cornerRatio);

    // 1) 外侧不透明白描边：小尺寸角标压在复杂图像上时，靠它把边界拉出来
    {
        const Gdiplus::RectF outer(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f,
                                   static_cast<float>(tileW) - 1.0f,
                                   static_cast<float>(tileH) - 1.0f);
        Gdiplus::GraphicsPath outerPath;
        AddRoundedRect(outerPath, outer, radius + static_cast<float>(strokeW));
        const BYTE sr = static_cast<BYTE>((outerStrokeColor >> 16) & 0xFF);
        const BYTE sg = static_cast<BYTE>((outerStrokeColor >> 8) & 0xFF);
        const BYTE sb = static_cast<BYTE>(outerStrokeColor & 0xFF);
        Gdiplus::SolidBrush white(Gdiplus::Color(255, sr, sg, sb));
        g.FillPath(&white, &outerPath);
    }

    // 2) 彩色块（内缩 strokeW）
    const Gdiplus::RectF r(static_cast<float>(x + strokeW) + 0.5f,
                           static_cast<float>(y + strokeW) + 0.5f,
                           static_cast<float>(bodyW) - 1.0f,
                           static_cast<float>(bodyH) - 1.0f);
    Gdiplus::GraphicsPath path;
    AddRoundedRect(path, r, radius);

    const BYTE br = static_cast<BYTE>((style->bg >> 16) & 0xFF);
    const BYTE bgc = static_cast<BYTE>((style->bg >> 8) & 0xFF);
    const BYTE bb = static_cast<BYTE>(style->bg & 0xFF);
    Gdiplus::SolidBrush brush(Gdiplus::Color(255, br, bgc, bb));
    g.FillPath(&brush, &path);

    // 3) 白色 25% 内描边：保证深色内容上也有边界
    Gdiplus::Pen pen(Gdiplus::Color(64, 255, 255, 255), 1.0f);
    g.DrawPath(&pen, &path);

    // 4) 文本
    const BYTE fr = static_cast<BYTE>((style->fg >> 16) & 0xFF);
    const BYTE fg = static_cast<BYTE>((style->fg >> 8) & 0xFF);
    const BYTE fb = static_cast<BYTE>(style->fg & 0xFF);
    Gdiplus::Font font(&family, static_cast<Gdiplus::REAL>(fontPx), Gdiplus::FontStyleBold,
                       Gdiplus::UnitPixel);
    Gdiplus::SolidBrush textBrush(Gdiplus::Color(255, fr, fg, fb));
    g.DrawString(wide, -1, &font, r, &fmt, &textBrush);
    return true;
}

// 插件返回的 BGRA（预乘）→ HBITMAP。缩略图尺寸很小，拷一次可忽略。
HBITMAP BgraToHBitmap(const uint8_t* bgra, uint32_t w, uint32_t h, uint32_t stride) {
    if (!bgra || w == 0 || h == 0 || stride < w * 4) return nullptr;
    v233::Bitmap32 bmp;
    bmp.width = w;
    bmp.height = h;
    bmp.pixels.resize(static_cast<size_t>(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* src = bgra + static_cast<size_t>(y) * stride;
        std::memcpy(bmp.pixels.data() + static_cast<size_t>(y) * w * 4, src,
                    static_cast<size_t>(w) * 4);
    }
    return v233::CreateHBitmap(bmp);
}

// 三条成功路径共用的最终合成：
//   - 透明方形画布（边长 = 请求档位 cx，上限 1024），Explorer 不再需要二次缩放
//   - 原图等比居中，**只缩小不放大**（小图按原生像素显示，不糊）；
//     仅「大图解码失败后降档重试」这一条路径允许放大回请求档位，
//     否则它在同档位里会显得比邻居小一圈。
//   - 右下角画角标，尺寸只跟档位走
HBITMAP FinalizeThumbnail(const uint8_t* bgra, uint32_t w, uint32_t h, uint32_t stride,
                          const char* format, UINT cx, bool allowUpscale = false) {
    if (!bgra || w == 0 || h == 0 || stride < w * 4 || cx == 0) return nullptr;
    EnsureGdiplus();
    if (!g_gdiplusReady) return BgraToHBitmap(bgra, w, h, stride);  // 极端降级：不画角标

    const uint32_t side = (std::min)(static_cast<uint32_t>(cx), 1024u);
    if (side == 0) return nullptr;

    // 解码器约定：32bpp 预乘 alpha（PBGRA）
    Gdiplus::Bitmap src(static_cast<INT>(w), static_cast<INT>(h), static_cast<INT>(stride),
                        PixelFormat32bppPARGB, const_cast<BYTE*>(bgra));
    if (src.GetLastStatus() != Gdiplus::Ok) return nullptr;

    Gdiplus::Bitmap canvas(static_cast<INT>(side), static_cast<INT>(side),
                           PixelFormat32bppPARGB);
    if (canvas.GetLastStatus() != Gdiplus::Ok) return nullptr;

    Gdiplus::Graphics g(&canvas);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    double scale = (std::min)(static_cast<double>(side) / static_cast<double>(w),
                              static_cast<double>(side) / static_cast<double>(h));
    if (!allowUpscale) scale = (std::min)(scale, 1.0);
    const int dw = (std::max)(1, static_cast<int>(std::lround(w * scale)));
    const int dh = (std::max)(1, static_cast<int>(std::lround(h * scale)));
    const int ox = (static_cast<int>(side) - dw) / 2;
    const int oy = (static_cast<int>(side) - dh) / 2;
    if (dw == static_cast<int>(w) && dh == static_cast<int>(h)) {
        g.DrawImage(&src, ox, oy);  // 1:1，不重采样
    } else {
        g.DrawImage(&src, ox, oy, dw, dh);
    }

    DrawBadge(g, static_cast<int>(side), static_cast<int>(side), format, side);
    g.Flush(Gdiplus::FlushIntentionSync);

    Gdiplus::Rect lockRect(0, 0, static_cast<INT>(side), static_cast<INT>(side));
    Gdiplus::BitmapData bd{};
    if (canvas.LockBits(&lockRect, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &bd) !=
        Gdiplus::Ok) {
        return nullptr;
    }
    v233::Bitmap32 out;
    out.width = side;
    out.height = side;
    out.pixels.resize(static_cast<size_t>(side) * side * 4);
    const uint8_t* base = static_cast<const uint8_t*>(bd.Scan0);
    for (uint32_t y = 0; y < side; ++y) {
        const uint8_t* row = base + static_cast<ptrdiff_t>(y) * bd.Stride;
        std::memcpy(out.pixels.data() + static_cast<size_t>(y) * side * 4, row,
                    static_cast<size_t>(side) * 4);
    }
    canvas.UnlockBits(&bd);
    return v233::CreateHBitmap(out);
}

}  // namespace

// ---------------------------------------------------------------- provider

class ThumbProvider final : public IThumbnailProvider,
                            public IInitializeWithFile,
                            public IInitializeWithStream {
public:
    ThumbProvider() { g_lockCount.fetch_add(1); }

    ~ThumbProvider() {
        if (stream_) {
            stream_->Release();
            stream_ = nullptr;
        }
        g_lockCount.fetch_sub(1);
    }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IThumbnailProvider) {
            *ppv = static_cast<IThumbnailProvider*>(this);
        } else if (riid == IID_IInitializeWithFile) {
            *ppv = static_cast<IInitializeWithFile*>(this);
        } else if (riid == IID_IInitializeWithStream) {
            *ppv = static_cast<IInitializeWithStream*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(ref_.fetch_add(1) + 1); }

    IFACEMETHODIMP_(ULONG) Release() override {
        const ULONG left = static_cast<ULONG>(ref_.fetch_sub(1) - 1);
        if (left == 0) delete this;
        return left;
    }

    // 有路径：只嗅探一小段，其余交给插件自己按路径读（大文件不用整个进内存）
    IFACEMETHODIMP Initialize(LPCWSTR filePath, DWORD /*mode*/) override {
        if (!filePath) return E_INVALIDARG;
        try {
            path_ = filePath;
            loaded_ = PeekFile(path_, 64 * 1024, head_);

            HANDLE file = CreateFileW(path_.c_str(), GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER size{};
                if (GetFileSizeEx(file, &size)) fileSize_ = static_cast<uint64_t>(size.QuadPart);
                CloseHandle(file);
            }
        } catch (...) {
            loaded_ = false;
        }
        return S_OK;
    }

    // 资源管理器实际多走这条路（IInitializeWithStream 优先）。
    // 读前 8MB：图像资源与内嵌缩略图都在这个范围内；不够时插件会让你重试。
    IFACEMETHODIMP Initialize(IStream* stream, DWORD /*mode*/) override {
        if (!stream) return E_INVALIDARG;
        try {
            constexpr ULONG kBudget = 8u << 20;
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            head_.resize(kBudget);
            ULONG read = 0;
            const HRESULT hr = stream->Read(head_.data(), kBudget, &read);
            if (FAILED(hr)) return hr;
            head_.resize(read);
            loaded_ = !head_.empty();

            STATSTG stat{};
            HRESULT status = stream->Stat(&stat, STATFLAG_DEFAULT);
            if (SUCCEEDED(status)) {
                fileSize_ = static_cast<uint64_t>(stat.cbSize.QuadPart);
                try {
                    if (stat.pwcsName && *stat.pwcsName &&
                        (wcschr(stat.pwcsName, L'\\') || wcschr(stat.pwcsName, L'/')))
                        path_ = stat.pwcsName;
                } catch (...) {
                    if (stat.pwcsName) CoTaskMemFree(stat.pwcsName);
                    throw;
                }
                if (stat.pwcsName) CoTaskMemFree(stat.pwcsName);
                if (fileSize_ > 0) {
                    stream_ = stream;
                    stream_->AddRef();
                }
            } else {
                // STAT may be unsupported; for Shell icon-role detection only
                // use a name explicitly returned by STAT, never stream bytes.
                fileSize_ = 0;
            }
        } catch (...) {
            loaded_ = false;
        }
        return S_OK;
    }

    IFACEMETHODIMP GetThumbnail(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* alphaType) override {
        if (!phbmp || !alphaType) return E_POINTER;
        *phbmp = nullptr;
        *alphaType = WTSAT_UNKNOWN;

        if (!loaded_ || head_.empty()) return E_NOTIMPL;

        EnsureDecoders();

        // 用路径优先选取：OBJ 是纯文本、二进制 STL 的头是导出器名字，
        // 只靠 head 嗅探认不出来（实测 test.obj / test.stl 会落到 WIC 并失败）。
        const v233_decoder_v1* decoder = v233::plugin::PickForPath(
            path_.empty() ? nullptr : path_.c_str(), head_.data(), head_.size());
        if (!decoder) {
            // 没有插件认领：走 WIC（PNG / JPG / GIF / BMP / TIFF / ICO / HEIC …）
            // 这样这类格式也能带上角标 —— 之前它们是 Windows 自己出图，我们插不上手。
            if (ReturnFromWic(cx, phbmp, alphaType)) return S_OK;
            return E_NOTIMPL;
        }

        const std::string extLabel = ExtensionLabel();
        std::vector<uint8_t> packageCandidate;
        // Explorer normally hands thumbnail handlers an anonymous IStream, so
        // path-based identification is not available on the real Shell path.
        // Use the full-file SHA-256 of a known package icon instead. A byte-
        // identical copy is indistinguishable from the package asset here.
        const auto packageIndex = PackageLogoIndex();
        const bool indexedPackageLogo = extLabel == "PNG" && fileSize_ > 0 &&
            fileSize_ <= (1u << 20) && LoadWholeFile(packageCandidate) &&
            v233::thumb::MatchesPackageLogo(packageCandidate, *packageIndex);

        v233::plugin::InvokeContext ctx;
        ctx.path = path_;
        ctx.head = head_.data();
        ctx.headSize = head_.size();
        ctx.fileSize = fileSize_;
        ctx.appDir = ModuleDirectory();
        // AI 用 -1 表示"全部画板拼合"；其它格式忽略这个字段
        ctx.page = -1;
        ctx.targetLongest = cx;

        v233_result result = v233::plugin::Invoke(decoder, ctx);

        // 插件说数据不够 → 先试着把整个文件给它
        if (result.status == V233_ERR_NEED_MORE) {
            v233::plugin::Release(result);
            if (LoadWholeFile(head_)) {
                ctx.head = head_.data();
                ctx.headSize = head_.size();
                result = v233::plugin::Invoke(decoder, ctx);
            } else {
                // 文件太大拿不到全量（LoadWholeFile 有上限），但缩略图其实
                // 往往就在文件开头的内嵌缩略图里。PSD 的逻辑是
                // “target <= 内嵌缩略图宽度” 才走内嵌快路径，所以逐级降 target
                // 把请求压到那个阈值以下，用内嵌图顶上。
                // 宁可给一张小图让系统放大，也好过整个退化成图标。
                for (const UINT smaller : {160u, 96u, 64u}) {
                    if (smaller >= cx) continue;
                    v233::plugin::InvokeContext retryCtx = ctx;
                    retryCtx.targetLongest = smaller;
                    result = v233::plugin::Invoke(decoder, retryCtx);
                    if (result.status == V233_OK && result.image.pixels) break;
                    v233::plugin::Release(result);
                }
            }
        }

        if (result.status != V233_OK || !result.image.pixels) {
            v233::plugin::Release(result);

            // 兜底：降一档再试一次。
            // 超高 DPI 下资源管理器会要 384 甚至更大，个别文件在那个尺寸上
            // 解码失败或超时，结果就是"这个文件没预览"。宁可给一张小一点的图
            // 让系统放大，也好过退回图标。
            if (cx > 256) {
                v233::plugin::InvokeContext retry = ctx;
                retry.targetLongest = 256;
                v233_result again = v233::plugin::Invoke(decoder, retry);
                if (again.status == V233_OK && again.image.pixels) {
                    HBITMAP hbmpSmall = indexedPackageLogo
                        ? CenterBgraToHBitmap(again.image.pixels, again.image.width,
                                              again.image.height, again.image.stride, cx)
                        : FinalizeThumbnail(
                            again.image.pixels, again.image.width, again.image.height,
                            again.image.stride, again.format, cx, /*allowUpscale=*/true);
                    v233::plugin::Release(again);
                    if (hbmpSmall) {
                        *phbmp = hbmpSmall;
                        *alphaType = WTSAT_ARGB;
                        return S_OK;
                    }
                } else {
                    v233::plugin::Release(again);
                }
            }
return E_NOTIMPL;
        }

        // The filename suffix is the user-visible format and is authoritative
        // whenever Shell provides a name. Pathless streams fall back to the
        // decoder-reported format.
        const char* format = result.format;
        const std::string decoded = format ? format : "";
        const std::string_view label = !extLabel.empty() ? std::string_view(extLabel)
                                                         : std::string_view(decoded);
        const std::string stableLabel(label);

        // 统一出口：方形画布 + 等比居中 + 右下角角标
        HBITMAP hbmp = indexedPackageLogo
            ? CenterBgraToHBitmap(result.image.pixels, result.image.width,
                                  result.image.height, result.image.stride, cx)
            : FinalizeThumbnail(result.image.pixels, result.image.width,
                                result.image.height, result.image.stride,
                                stableLabel.empty() ? nullptr : stableLabel.c_str(), cx);
        v233::plugin::Release(result);
        if (!hbmp) return E_NOTIMPL;

        *phbmp = hbmp;
        *alphaType = WTSAT_ARGB;
        return S_OK;
    }

private:
    // 从扩展名推角标文字：jpeg→JPG、tif→TIFF、heif→HEIC
    std::string ExtensionLabel() const {
        if (path_.empty()) return std::string();
        const size_t dot = path_.find_last_of(L'.');
        if (dot == std::wstring::npos) return std::string();
        const size_t slash = path_.find_last_of(L"\\/");
        if (slash != std::wstring::npos && dot < slash) return std::string();
        std::wstring ext = path_.substr(dot + 1);
        for (auto& ch : ext) ch = static_cast<wchar_t>(towupper(ch));
        std::string s;
        s.reserve(ext.size());
        for (wchar_t ch : ext) {
            if (ch > 0x7F) return {};
            s.push_back(static_cast<char>(ch));
        }
        if (s == "JPEG") s = "JPG";
        if (s == "TIF") s = "TIFF";
        if (s == "HEIF") s = "HEIC";
        if (s == "WDP") s = "JXR";   // WDP 与 JXR 是同一种格式的两种扩展名
        return s;
    }

    // 走 IStream 时没有路径、拿不到扩展名，只能靠文件头判断格式。
    // 位图格式的魔数都很短，几行就够。
    static std::string SniffLabel(const uint8_t* d, size_t n) {
        auto eq = [&](size_t off, const char* sig, size_t len) {
            return n >= off + len && std::memcmp(d + off, sig, len) == 0;
        };
        if (eq(0, "\x89PNG", 4)) return "PNG";
        if (eq(0, "\xFF\xD8\xFF", 3)) return "JPG";
        if (eq(0, "GIF8", 4)) return "GIF";
        if (eq(0, "BM", 2)) return "BMP";
        if (eq(0, "II\x2A\x00", 4) || eq(0, "MM\x00\x2A", 4)) return "TIFF";
        if (eq(0, "DDS ", 4)) return "DDS";
        if (eq(0, "II\xBC\x01", 4) || eq(0, "MM\x00\xBC", 4)) return "JXR";
        // SVG can start with an XML declaration, BOM, comments, or whitespace;
        // inspect a bounded textual prefix instead of requiring byte zero.
        if (n >= 4) {
            size_t pos = 0;
            if (n >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) pos = 3;
            while (pos < n && pos < 4096 && (d[pos] == ' ' || d[pos] == '\t' ||
                   d[pos] == '\r' || d[pos] == '\n')) ++pos;
            if (n - pos >= 4 && std::memcmp(d + pos, "<svg", 4) == 0) return "SVG";
            if (n - pos >= 5 && std::memcmp(d + pos, "<?xml", 5) == 0) {
                const std::string prefix(reinterpret_cast<const char*>(d + pos),
                                         std::min<size_t>(n - pos, 4096));
                if (prefix.find("<svg") != std::string::npos) return "SVG";
            }
        }
        if (n >= 12 && eq(0, "RIFF", 4) && eq(8, "WEBP", 4)) return "WEBP";
        if (n >= 12 && eq(4, "ftyp", 4)) {
            if (eq(8, "avif", 4) || eq(8, "avis", 4)) return "AVIF";
            if (eq(8, "heic", 4) || eq(8, "heix", 4) || eq(8, "hevc", 4) ||
                eq(8, "hevx", 4) || eq(8, "mif1", 4) || eq(8, "msf1", 4)) return "HEIC";
        }
        return std::string();
    }

    static HBITMAP CenterBgraToHBitmap(const uint8_t* bgra, uint32_t w,
                                      uint32_t h, uint32_t stride, UINT requested) {
        if (!bgra || !w || !h || stride < w * 4) return nullptr;
        const uint32_t side = std::min<UINT>(std::max<UINT>(requested, 1u), 1024u);
        std::vector<uint8_t> canvas;
        try { canvas.assign(static_cast<size_t>(side) * side * 4, 0); }
        catch (...) { return nullptr; }
        const double scale = std::min(static_cast<double>(side) / w,
                                      static_cast<double>(side) / h);
        const uint32_t outW = std::max(1u, static_cast<uint32_t>(std::lround(w * scale)));
        const uint32_t outH = std::max(1u, static_cast<uint32_t>(std::lround(h * scale)));
        const uint32_t left = (side - outW) / 2;
        const uint32_t top = (side - outH) / 2;
        for (uint32_t y = 0; y < outH; ++y) {
            const uint32_t sy = std::min(h - 1, static_cast<uint32_t>((static_cast<uint64_t>(y) * h) / outH));
            for (uint32_t x = 0; x < outW; ++x) {
                const uint32_t sx = std::min(w - 1, static_cast<uint32_t>((static_cast<uint64_t>(x) * w) / outW));
                std::memcpy(canvas.data() + (static_cast<size_t>(top + y) * side + left + x) * 4,
                            bgra + static_cast<size_t>(sy) * stride + sx * 4, 4);
            }
        }
        return BgraToHBitmap(canvas.data(), side, side, side * 4);
    }

    // 没有解码器插件认领时的兜底：WIC 直接解常见位图，同样画角标。
    // 解不了就返回 false，让资源管理器回退到图标，不假装成功。
    bool ReturnFromWic(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* alphaType) {
        // 必须拿**完整**数据。`head_` 上限 8MB（按路径初始化时更是只有 64KB），
        // 拿它去解一张 20MB 的 PNG，WIC 只解得出前面几行，
        // 剩下的填黑 —— 表现就是缩略图"只显示了上半截"。
        std::vector<uint8_t> data;
        if (!LoadWholeFile(data) || data.empty()) return false;

        v233::Bitmap32 bmp;
        if (!v233::DecodeToBgra(data.data(), data.size(), cx, 0, bmp)) return false;

        // Prefer the filename suffix for the badge. Only anonymous/pathless
        // streams without a name use magic-byte sniffing.
        std::string label = ExtensionLabel();
        if (label.empty()) label = SniffLabel(data.data(), data.size());
        const auto packageIndex = PackageLogoIndex();
        const bool indexedPackageLogo = label == "PNG" && data.size() <= (1u << 20) &&
            v233::thumb::MatchesPackageLogo(data, *packageIndex);
        HBITMAP hbmp = indexedPackageLogo
            ? CenterBgraToHBitmap(bmp.pixels.data(), bmp.width, bmp.height,
                                  bmp.width * 4, cx)
            : FinalizeThumbnail(bmp.pixels.data(), bmp.width, bmp.height, bmp.width * 4,
                                label.c_str(), cx);
        if (!hbmp) return false;
        *phbmp = hbmp;
        *alphaType = WTSAT_ARGB;
        return true;
    }

    // 把数据补全：优先按路径读文件，否则把整个 IStream 读进内存
    bool LoadWholeFile(std::vector<uint8_t>& out) {
        constexpr uint64_t kLimit = 192ull << 20;

        if (!path_.empty()) {
            HANDLE file = CreateFileW(path_.c_str(), GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return false;
            LARGE_INTEGER size{};
            const bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 &&
                            static_cast<uint64_t>(size.QuadPart) <= kLimit;
            if (!ok) {
                CloseHandle(file);
                return false;
            }
            out.resize(static_cast<size_t>(size.QuadPart));
            DWORD got = 0;
            const BOOL read = ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
            CloseHandle(file);
            if (!read || got != out.size()) return false;
            return true;
        }

        if (!stream_ || fileSize_ == 0 || fileSize_ > kLimit) return false;
        LARGE_INTEGER zero{};
        stream_->Seek(zero, STREAM_SEEK_SET, nullptr);
        out.resize(static_cast<size_t>(fileSize_));
        ULONG read = 0;
        if (FAILED(stream_->Read(out.data(), static_cast<ULONG>(out.size()), &read))) return false;
        out.resize(read);
        return !out.empty();
    }

    std::atomic<long> ref_{1};
    std::wstring path_;
    IStream* stream_ = nullptr;
    std::vector<uint8_t> head_;
    uint64_t fileSize_ = 0;
    bool loaded_ = false;
};

// ---------------------------------------------------------------- factory

class ClassFactory final : public IClassFactory {
public:
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(ref_.fetch_add(1) + 1); }

    IFACEMETHODIMP_(ULONG) Release() override {
        const ULONG left = static_cast<ULONG>(ref_.fetch_sub(1) - 1);
        if (left == 0) delete this;
        return left;
    }

    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* provider = new (std::nothrow) ThumbProvider();
        if (!provider) return E_OUTOFMEMORY;
        const HRESULT hr = provider->QueryInterface(riid, ppv);
        if (FAILED(hr)) {
            provider->Release();
            return hr;
        }
        // QueryInterface 已把宿主那份引用放进 *ppv；这里还掉构造时的初始引用。
        // 否则对象永远剩一个自我引用：不析构、head_ 8MB 与 IStream 全部泄漏，
        // g_lockCount 也永不归零，DllCanUnloadNow 恒 S_FALSE（DLL 永不可卸载）。
        provider->Release();
        return S_OK;
    }

    IFACEMETHODIMP LockServer(BOOL lock) override {
        if (lock) {
            g_lockCount.fetch_add(1);
        } else {
            g_lockCount.fetch_sub(1);
        }
        return S_OK;
    }

private:
    std::atomic<long> ref_{1};
};

// ---------------------------------------------------------------- exports

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_233Thumb) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) ClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    if (FAILED(hr)) {
        factory->Release();
        return hr;
    }
    // 与 ThumbProvider::CreateInstance 同理：还掉构造时的初始引用，
    // 宿主 Release 后引用归零，对象得以销毁。
    factory->Release();
    return S_OK;
}

STDAPI DllCanUnloadNow() { return g_lockCount.load() > 0 ? S_FALSE : S_OK; }

static LONG SetKeyString(HKEY root, LPCWSTR subkey, LPCWSTR value, LPCWSTR data) {
    HKEY key{};
    LONG rc = RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegSetValueExW(key, value, 0, REG_SZ, reinterpret_cast<const BYTE*>(data),
                        static_cast<DWORD>((wcslen(data) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return rc;
}

// 删掉「属于我们」的缩略图处理器注册。
// {e357fccd-a995-4576-b01f-234630154e96} 是 IThumbnailProvider 的通用 shell 扩展 GUID，
// 所有产品的缩略图处理器都挂在它下面；只有默认值是我们的 CLSID 时才能删。
static void RemoveHandlerIfOurs(HKEY root, const wchar_t* classKey, LPCWSTR clsid) {
    if (!classKey || !*classKey) return;
    std::wstring key = L"Software\\Classes\\";
    key += classKey;
    key += L"\\ShellEx\\{e357fccd-a995-4576-b01f-234630154e96}";
    wchar_t value[64]{};
    DWORD cb = sizeof(value);
    DWORD type = 0;
    if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, &type, value, &cb) ==
        ERROR_SUCCESS) {
        if (_wcsicmp(value, clsid) == 0) SHDeleteKeyW(root, key.c_str());
    }
}

// 扩展名不再写死：以实际安装的解码器为准。
// 这样加一个插件 DLL 就自动被注册，宿主的注册逻辑不用跟着改。
// WIC 能稳定解出来的位图格式。这些原来由 Windows 自己出缩略图，
// 我们插不上手；注册成我们的处理器后就能统一画角标。
const wchar_t* const kBitmapExtensions[] = {
    L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".tif", L".tiff",
    // 故意不含 .ico：图标文件是程序/文件夹在资源管理器里的门面，
    // 接管后会给别的软件图标叠上 [ICO] 角标。Windows 自己能出它的缩略图。
    L".heic", L".heif", L".avif", L".jxr", L".wdp",
};

std::vector<std::wstring> RegisteredExtensions() {
    EnsureDecoders();
    std::vector<std::wstring> exts;
    const std::wstring all = v233::plugin::AllExtensions();
    size_t pos = 0;
    while (pos < all.size()) {
        const size_t sep = all.find(L';', pos);
        const std::wstring one =
            all.substr(pos, (sep == std::wstring::npos) ? std::wstring::npos : sep - pos);
        pos = (sep == std::wstring::npos) ? all.size() : sep + 1;
        // Hard exclusion even if a future decoder declares it: icon files must
        // keep the shell's own thumbnails, not ours with a format badge.
        if (!one.empty() && _wcsicmp(one.c_str(), L".ico") != 0) exts.push_back(one);
    }
    for (const wchar_t* ext : kBitmapExtensions) {
        if (std::find(exts.begin(), exts.end(), ext) == exts.end()) exts.push_back(ext);
    }
    if (exts.empty()) {  // 插件全没了：保留原有扩展名，避免被误判为"该注销"
        exts = {L".psd", L".psb", L".ai", L".pdf", L".eps", L".svg"};
    }
    return exts;
}

STDAPI DllRegisterServer() {
    wchar_t dllPath[MAX_PATH]{};
    if (!GetModuleFileNameW(g_module, dllPath, MAX_PATH)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    wchar_t clsid[64]{};
    StringFromGUID2(CLSID_233Thumb, clsid, 64);

    // HKCU, NOT HKLM — the installer is user-level (zero UAC) and a non-elevated
    // regsvr32 against HKLM fails silently at /s. Also matches register-thumb.ps1,
    // so the portable helpers and the installer write the same place.
    std::wstring base = L"Software\\Classes\\CLSID\\";
    base += clsid;

    LONG rc = SetKeyString(HKEY_CURRENT_USER, base.c_str(), nullptr, kProviderName);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    std::wstring inproc = base + L"\\InprocServer32";
    rc = SetKeyString(HKEY_CURRENT_USER, inproc.c_str(), nullptr, dllPath);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    rc = SetKeyString(HKEY_CURRENT_USER, inproc.c_str(), L"ThreadingModel", L"Apartment");
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    for (const auto& ext : RegisteredExtensions()) {
        std::wstring key = L"Software\\Classes\\";
        key += ext;
        key += L"\\ShellEx\\{e357fccd-a995-4576-b01f-234630154e96}";
        rc = SetKeyString(HKEY_CURRENT_USER, key.c_str(), nullptr, clsid);
        if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    }

    // 迁移清理：旧版本（或手工 regsvr32 旧 DLL）可能留下 .ico 注册。
    // 只删值属于我们 CLSID 的键——{e357...} 是所有缩略图处理器共用的 GUID，
    // 无条件删键会误伤别的产品的注册。
    RemoveHandlerIfOurs(HKEY_CURRENT_USER, L".ico", clsid);
    RemoveHandlerIfOurs(HKEY_CURRENT_USER, L"AsepriteFile", clsid);

    SetKeyString(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
                 clsid, kProviderName);
    return S_OK;
}

STDAPI DllUnregisterServer() {
    wchar_t clsid[64]{};
    StringFromGUID2(CLSID_233Thumb, clsid, 64);

    for (const auto& ext : RegisteredExtensions()) {
        RemoveHandlerIfOurs(HKEY_CURRENT_USER, ext.c_str(), clsid);
    }
    // 清理旧版本不再注册的遗留项（只当值确实属于我们时）
    RemoveHandlerIfOurs(HKEY_CURRENT_USER, L".ico", clsid);
    RemoveHandlerIfOurs(HKEY_CURRENT_USER, L"AsepriteFile", clsid);

    std::wstring base = L"Software\\Classes\\CLSID\\";
    base += clsid;
    SHDeleteKeyW(HKEY_CURRENT_USER, base.c_str());
    SHDeleteValueW(HKEY_CURRENT_USER,
                   L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
                   clsid);
    return S_OK;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = inst;
        DisableThreadLibraryCalls(inst);
    }
    return TRUE;
}
