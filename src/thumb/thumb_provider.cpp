// thumb_provider.cpp — 233View 缩略图处理器（Shell 扩展）
//
// 宿主职责仅此三件：
//   1. 准备文件头和可选的按位置读取接口（支持没有文件名的 IStream）。
//   2. 问解码器注册表"谁能处理"，把活派给插件
//   3. 将解码后的预乘 BGRA 和顶部格式横幅合成 HBITMAP。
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
#include "v233/scene3d.h"
#include "package_logo_match.h"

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

// ---------------------------------------------------------- Explorer 格式横幅
// 尺寸一律按 Shell 请求的物理像素计算，不依赖显示器 DPI 或看图器主题。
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

// 只用于资源管理器。看图器的设置页继续使用自己的深色标签。
struct BannerStyle {
    const char* label;
    uint32_t rgb;
};

constexpr BannerStyle kBanners[] = {
    {"PNG",  0x54BC7B}, {"PSD",  0x439ED7}, {"PSB",  0x327DB6}, {"PS",   0x439ED7},
    {"JPG",  0xE18B41}, {"GIF",  0xBC5798}, {"BMP",  0x70849B}, {"TIFF", 0x8971CA},
    {"AI",   0xE68021}, {"PDF",  0xD94D49}, {"EPS",  0x667686}, {"SVG",  0xC57D31},
    {"HEIC", 0x249F91}, {"AVIF", 0x76A646}, {"JXR",  0xA463BB}, {"WEBP", 0x249FB4},
    {"FBX",  0x248BA3}, {"GLB",  0x5979BB}, {"GLTF", 0x497EB6}, {"OBJ",  0x6470AD},
    {"STL",  0x428B94}, {"ASE",  0x9564CE}, {"SAI",  0x4A8BC6}, {"DDS",  0x528ABA},
    {"JXL",  0x7966C5}, {"TGA",  0xC07650}, {"ARW",  0xB38A3A}, {"CR2",  0xB38A3A},
    {"DNG",  0xB38A3A}, {"NEF",  0xB38A3A}, {"RAW",  0xB38A3A},
};

const BannerStyle* BannerFor(const char* format) {
    if (!format || !*format) return nullptr;
    for (const auto& style : kBanners) {
        if (_stricmp(style.label, format) == 0) return &style;
    }
    return nullptr;  // ICO 等系统图标不参与
}

int BannerHeight(int side) {
    // Explorer 可能把 256/768 缓存直接缩回约 90 像素。所有常用档均按
    // 96 像素画布上 12 像素的比例绘制，避免同一行出现 11 和 7 像素两种横幅。
    // 只有小于 80 像素的单独请求使用最低字高，并保留至少半幅给内容。
    const int minHeight = std::min(10, 6 + side / 16);
    return std::min((side + 1) / 2, std::max((side + 4) / 8, minHeight));
}

void DrawBanner(Gdiplus::Graphics& g, int side, int height, const BannerStyle& style) {
    using namespace Gdiplus;
    g.SetSmoothingMode(SmoothingModeNone);
    g.SetPixelOffsetMode(PixelOffsetModeNone);
    SolidBrush background(Color(0xFF000000u | style.rgb));
    g.FillRectangle(&background, 0, 0, side, height);

    // 用大写字形的实际轮廓定位。按行高居中会被字体留给下伸笔画的空白推偏。
    WCHAR text[16]{};
    int n = 0;
    while (n < 15 && style.label[n]) {
        text[n] = static_cast<WCHAR>(style.label[n]);
        ++n;
    }
    // 保持字重，避免大档位的细字在缓存缩小时丢失笔画。
    FontFamily font(L"Segoe UI Semibold");
    GraphicsPath glyphs;
    if (glyphs.AddString(text, n, font.IsAvailable() ? &font : FontFamily::GenericSansSerif(),
                         FontStyleRegular, 64.f, PointF(0, 0), StringFormat::GenericTypographic()) != Ok)
        return;
    RectF box;
    if (glyphs.GetBounds(&box) != Ok || box.Width <= 0 || box.Height <= 0) return;
    const float cap = std::round(height * (height <= 10 ? 0.70f : 2.f / 3.f));
    const float factor = std::min(cap / box.Height, (side - 2.f) / box.Width);
    if (factor <= 0) return;
    const float x = (side - box.Width * factor) * 0.5f - box.X * factor;
    const float y = (height - box.Height * factor) * 0.5f - box.Y * factor;
    Matrix transform(factor, 0, 0, factor, x, y);
    glyphs.Transform(&transform);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    SolidBrush white(Color(255, 255, 255, 255));
    g.FillPath(&white, &glyphs);
}

// 棋盘格仅铺在图片矩形下方。透明像素显示方格，不透明图片会完全覆盖它。
void DrawTransparencyGrid(Gdiplus::Graphics& g, const Gdiplus::Rect& bounds, int side) {
    using namespace Gdiplus;
    const int unit = std::max(2, (side + 36) / 72);
    Bitmap tile(2 * unit, 2 * unit, PixelFormat32bppPARGB);
    {
        Graphics tg(&tile);
        tg.Clear(Color(255, 255, 255, 255));
        SolidBrush gray(Color(255, 204, 204, 204));
        tg.FillRectangle(&gray, 0, 0, unit, unit);
        tg.FillRectangle(&gray, unit, unit, unit, unit);
    }
    TextureBrush pattern(&tile, WrapModeTile);
    pattern.TranslateTransform(static_cast<float>(bounds.X), static_cast<float>(bounds.Y));
    g.FillRectangle(&pattern, bounds);
}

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

// WIC、插件和降档重试共用。横幅永远从方形画布 (0,0) 开始，
// 与内容比例无关。极小原图也需要足够的画布来显示完整格式名。
HBITMAP FinalizeThumbnail(const uint8_t* bgra, uint32_t w, uint32_t h, uint32_t stride,
                          const char* format, UINT cx, bool allowUpscale = false) {
    if (!bgra || w == 0 || h == 0 || stride < w * 4 || cx == 0) return nullptr;
    EnsureGdiplus();
    if (!g_gdiplusReady) return BgraToHBitmap(bgra, w, h, stride);

    const auto* banner = BannerFor(format);
    const uint32_t slot = std::min(cx, 1024u);
    const int side = static_cast<int>(banner || allowUpscale ? slot : std::min(slot, std::max(w, h)));
    const int bar = banner ? BannerHeight(side) : 0;
    const int available = side - bar;

    // 解码器约定：32bpp 预乘 alpha（PBGRA）
    Gdiplus::Bitmap src(static_cast<INT>(w), static_cast<INT>(h), static_cast<INT>(stride),
                        PixelFormat32bppPARGB, const_cast<BYTE*>(bgra));
    if (src.GetLastStatus() != Gdiplus::Ok) return nullptr;

    Gdiplus::Bitmap canvas(static_cast<INT>(side), static_cast<INT>(side),
                           PixelFormat32bppPARGB);
    if (canvas.GetLastStatus() != Gdiplus::Ok) return nullptr;

    Gdiplus::Graphics g(&canvas);
    g.SetPageUnit(Gdiplus::UnitPixel);
    g.Clear(banner ? Gdiplus::Color(255, 255, 255, 255) : Gdiplus::Color(0, 0, 0, 0));
    if (available > 0) {
        const double scale = std::min(static_cast<double>(side) / w, static_cast<double>(available) / h);
        const int dw = std::clamp(static_cast<int>(std::lround(w * scale)), 1, side);
        const int dh = std::clamp(static_cast<int>(std::lround(h * scale)), 1, available);
        const Gdiplus::Rect dest((side - dw) / 2, bar + (available - dh) / 2, dw, dh);
        if (banner) DrawTransparencyGrid(g, dest, side);
        g.SetInterpolationMode(scale >= 4.0 ? Gdiplus::InterpolationModeNearestNeighbor
                                           : Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::ImageAttributes attributes;
        attributes.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        if (g.DrawImage(&src, dest, 0, 0, static_cast<int>(w), static_cast<int>(h),
                        Gdiplus::UnitPixel, &attributes) != Gdiplus::Ok)
            return nullptr;
    }
    if (banner) DrawBanner(g, side, bar, *banner);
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
    for (int y = 0; y < side; ++y) {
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
    // 先读前 8 MiB，后续按需读取。大文件的预览可能在资源区末尾或文件尾。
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
                    // 仅有文件名时可用于标签，不能当作当前目录下的文件打开。
                    if (stat.pwcsName) streamName_ = stat.pwcsName;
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

        if (!loaded_ || head_.empty() || cx == 0) return E_NOTIMPL;
        // Shell 缓存上限也是 1024，避免插件按异常的大请求分配像素。
        cx = std::min(cx, 1024u);

        // 原生位图不需要初始化插件，匿名流与文件使用相同的格式探测。
        const bool native = *v233::plugin::NativeBitmapFormat(head_.data(), head_.size()) != 0;
        if (!native) EnsureDecoders();
        const v233_decoder_v1* decoder = v233::plugin::PickForPath(
            path_.empty() ? nullptr : path_.c_str(), head_.data(), head_.size());
        // Explorer 的匿名流没有原路径，路径型 3D 插件无法接手。
        // 仅处理自包含数据，不写临时模型、不查找同目录贴图。
        if (path_.empty() && !native && (!decoder || (decoder->id && std::strcmp(decoder->id, "scene3d") == 0))) {
            try {
                if (HBITMAP model = ModelStreamThumbnail(cx)) {
                    *phbmp = model;
                    *alphaType = WTSAT_ARGB;
                    return S_OK;
                }
            } catch (...) { return E_NOTIMPL; }
            if (decoder) return E_NOTIMPL;
        }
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

        // Preserve the whole-file ceiling. Large PSD/PDF decoders can seek
        // in the same Shell stream, even when Stat supplied no usable path.
        const v233_source source{this, &ReadRange};
        if (stream_ && fileSize_ > kWholeFileLimit) ctx.source = &source;

        bool allowUpscale = false;
        v233_result result = v233::plugin::Invoke(decoder, ctx);

        // 插件说数据不够 → 先试着把整个文件给它
        if (result.status == V233_ERR_NEED_MORE) {
            v233::plugin::Release(result);
            std::vector<uint8_t> whole;
            if (LoadWholeFile(whole) && whole.size() > head_.size()) {
                head_.swap(whole);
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

            // 降档仅改变渲染尺寸，标签和应用图标豁免始终走同一出口。
            if (cx <= 256) return E_NOTIMPL;
            ctx.targetLongest = 256;
            result = v233::plugin::Invoke(decoder, ctx);
            if (result.status != V233_OK || !result.image.pixels) {
                v233::plugin::Release(result);
                return E_NOTIMPL;
            }
            allowUpscale = true;
        }

        const char* label = extLabel.empty() ? result.format : extLabel.c_str();

        // 统一出口：应用图标保留原样，普通文件由顶部横幅与等比预览组成。
        HBITMAP hbmp = indexedPackageLogo
            ? CenterBgraToHBitmap(result.image.pixels, result.image.width,
                                  result.image.height, result.image.stride, cx)
            : FinalizeThumbnail(result.image.pixels, result.image.width,
                                result.image.height, result.image.stride,
                                label, cx, allowUpscale);
        v233::plugin::Release(result);
        if (!hbmp) return E_NOTIMPL;

        *phbmp = hbmp;
        *alphaType = WTSAT_ARGB;
        return S_OK;
    }

private:
    static constexpr uint64_t kWholeFileLimit = 192ull << 20;

    static int ReadRange(void* user, uint64_t offset, uint8_t* dest, uint32_t bytes) {
        const auto& self = *static_cast<ThumbProvider*>(user);
        if (!dest || !self.stream_ || offset > self.fileSize_ ||
            bytes > self.fileSize_ - offset || offset > INT64_MAX) return 0;
        if (offset < self.head_.size()) {
            const auto n = std::min<size_t>(bytes, self.head_.size() - size_t(offset));
            std::memcpy(dest, self.head_.data() + size_t(offset), n);
            offset += n;
            dest += n;
            bytes -= static_cast<uint32_t>(n);
        }
        if (!bytes) return 1;
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(offset);
        ULARGE_INTEGER actual{};
        if (FAILED(self.stream_->Seek(pos, STREAM_SEEK_SET, &actual)) ||
            actual.QuadPart != offset) return 0;
        while (bytes) {
            const ULONG chunk = std::min<ULONG>(bytes, 1u << 20);
            ULONG got = 0;
            if (FAILED(self.stream_->Read(dest, chunk, &got)) || !got || got > chunk) return 0;
            dest += got;
            bytes -= got;
        }
        return 1;
    }

    HBITMAP ModelStreamThumbnail(UINT cx) {
        if (fileSize_ > (32u << 20)) return nullptr;
        const std::string_view head(reinterpret_cast<const char*>(head_.data()),
                                    std::min<size_t>(head_.size(), 65536));
        uint32_t triangles = 0;
        if (head.size() >= 84) std::memcpy(&triangles, head.data() + 80, 4);
        const char* ext = nullptr;
        if (head.starts_with("Kaydara FBX Binary") ||
            (head.starts_with("; FBX") && head.find("FBXHeaderExtension") != head.npos)) ext = "fbx";
        else if (head.starts_with("glTF")) ext = "glb";
        else if (head.find("\"asset\"") != head.npos && head.find("\"version\"") != head.npos &&
                 head.find_first_not_of(" \r\n\t") == head.find('{') && head.find('{') != head.npos) ext = "gltf";
        else if ((head.starts_with("solid") && head.find("facet") != head.npos) ||
                 (triangles && fileSize_ == 84ull + triangles * 50ull)) ext = "stl";
        else if (head.starts_with("v ") || head.find("\nv ") != head.npos) ext = "obj";
        if (!ext) return nullptr;

        std::vector<uint8_t> bytes;
        std::span<const uint8_t> model(head_);
        if (fileSize_ > head_.size()) {
            if (!LoadWholeFile(bytes)) return nullptr;
            model = bytes;
        }
        using namespace v233::scene3d;
        Scene scene;
        if (!LoadSceneFromMemory(model, ext, scene) || scene.triangle_count > kMaxTriangles) return nullptr;
        RenderOptions opt;
        opt.width = opt.height = cx;
        std::vector<uint8_t> pixels;
        if (!Render(scene, Camera{}, opt, pixels, nullptr)) return nullptr;
        const auto name = ExtensionLabel();
        return FinalizeThumbnail(pixels.data(), cx, cx, cx * 4,
                                 name.empty() ? scene.format.c_str() : name.c_str(), cx);
    }

    // 从扩展名推角标文字：jpeg→JPG、tif→TIFF、heif→HEIC
    std::string ExtensionLabel() const {
        const auto& name = path_.empty() ? streamName_ : path_;
        if (name.empty()) return std::string();
        const size_t dot = name.find_last_of(L'.');
        if (dot == std::wstring::npos) return std::string();
        const size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos && dot < slash) return std::string();
        std::wstring ext = name.substr(dot + 1);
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
        if (label.empty()) label = v233::plugin::NativeBitmapFormat(data.data(), data.size());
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
        constexpr uint64_t kLimit = kWholeFileLimit;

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

        if (!head_.empty() && (head_.size() == fileSize_ || (!fileSize_ && head_.size() < (8u << 20)))) {
            out = head_;
            return true;
        }
        if (!stream_ || fileSize_ == 0 || fileSize_ > kLimit) return false;
        LARGE_INTEGER zero{};
        if (FAILED(stream_->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;
        out.resize(static_cast<size_t>(fileSize_));
        ULONG read = 0;
        if (FAILED(stream_->Read(out.data(), static_cast<ULONG>(out.size()), &read))) return false;
        out.resize(read);
        return read == fileSize_;
    }

    std::atomic<long> ref_{1};
    std::wstring path_;
    std::wstring streamName_;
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
