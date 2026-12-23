// pdf.cpp — PDF / AI 渲染与 EPS 预览块解码
#include "v233/pdf.h"
#include "v233_decoder.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace v233 {
namespace {

// ---------------------------------------------------------------- PDFium ABI
// 只声明用到的最小集合。刻意不 include pdfium 的头、也不链导入库：
// 全部通过 GetProcAddress 拿函数指针，跨 CRT 安全，且 pdfium.dll 缺失时可降级。
using FPDF_DOCUMENT = void*;
using FPDF_PAGE = void*;
using FPDF_BITMAP = void*;
using FPDF_PAGEOBJECT = void*;  // 页面对象（path/text/image），只在画板外探测里用

struct FS_SIZEF {
    float width;
    float height;
};

constexpr int kFPDFBitmapBGRA = 4;
constexpr int kFPDFAnnot = 0x01;

// Same layout and calling conventions as FPDF_FILEACCESS (fpdfview.h).
struct FileAccess {
    unsigned long length;
    int (*getBlock)(void*, unsigned long, unsigned char*, unsigned long);
    void* param;
};

struct PdfApi {
    HMODULE module = nullptr;
    void(__stdcall* InitLibrary)() = nullptr;
    FPDF_DOCUMENT(__stdcall* LoadMemDocument)(const void*, int, const char*) = nullptr;
    FPDF_DOCUMENT(__stdcall* LoadCustomDocument)(FileAccess*, const char*) = nullptr;
    void(__stdcall* CloseDocument)(FPDF_DOCUMENT) = nullptr;
    int(__stdcall* GetPageCount)(FPDF_DOCUMENT) = nullptr;
    FPDF_PAGE(__stdcall* LoadPage)(FPDF_DOCUMENT, int) = nullptr;
    void(__stdcall* ClosePage)(FPDF_PAGE) = nullptr;
    int(__stdcall* GetPageSizeByIndexF)(FPDF_DOCUMENT, int, FS_SIZEF*) = nullptr;
    FPDF_BITMAP(__stdcall* BitmapCreateEx)(int, int, int, void*, int) = nullptr;
    void(__stdcall* BitmapDestroy)(FPDF_BITMAP) = nullptr;
    void(__stdcall* RenderPageBitmap)(FPDF_BITMAP, FPDF_PAGE, int, int, int, int, int,
                                      int) = nullptr;
    unsigned long(__stdcall* GetLastError)() = nullptr;
    // 可选：对象遍历（fpdf_edit.h）。某些精简版 pdfium 不带，缺失时只降级，不影响渲染。
    int(__stdcall* PageCountObjects)(FPDF_PAGE) = nullptr;
    FPDF_PAGEOBJECT(__stdcall* PageGetObject)(FPDF_PAGE, int) = nullptr;
    int(__stdcall* PageObjGetBounds)(FPDF_PAGEOBJECT, float*, float*, float*, float*) = nullptr;
};

PdfApi g_api;
std::once_flag g_initOnce;
bool g_initDone = false;
std::string g_initError = "not initialized";
std::wstring g_libraryDir;

// PDFium 的渲染路径不是全线程安全的，串行化最省心（缩略图请求本来就是串行的）
SRWLOCK g_renderLock = SRWLOCK_INIT;

std::wstring ModuleDirectory(HMODULE module) {
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(module, path, MAX_PATH)) return L"";
    std::wstring s(path);
    const size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : s.substr(0, pos);
}

template <typename T>
bool Resolve(HMODULE mod, const char* name, T& out) {
    out = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(mod, name)));
    return out != nullptr;
}

void DoInit() {
    g_initDone = true;

    std::vector<std::wstring> candidates;
    if (!g_libraryDir.empty()) candidates.push_back(g_libraryDir + L"\\pdfium.dll");
    const std::wstring exeDir = ModuleDirectory(nullptr);
    if (!exeDir.empty()) candidates.push_back(exeDir + L"\\pdfium.dll");
    candidates.push_back(L"pdfium.dll");

    for (const auto& candidate : candidates) {
        HMODULE mod = LoadLibraryW(candidate.c_str());
        if (!mod) continue;

        PdfApi api;
        api.module = mod;
        const bool ok =
            Resolve(mod, "FPDF_InitLibrary", api.InitLibrary) &&
            Resolve(mod, "FPDF_LoadMemDocument", api.LoadMemDocument) &&
            Resolve(mod, "FPDF_CloseDocument", api.CloseDocument) &&
            Resolve(mod, "FPDF_GetPageCount", api.GetPageCount) &&
            Resolve(mod, "FPDF_LoadPage", api.LoadPage) &&
            Resolve(mod, "FPDF_ClosePage", api.ClosePage) &&
            Resolve(mod, "FPDF_GetPageSizeByIndexF", api.GetPageSizeByIndexF) &&
            Resolve(mod, "FPDFBitmap_CreateEx", api.BitmapCreateEx) &&
            Resolve(mod, "FPDFBitmap_Destroy", api.BitmapDestroy) &&
            Resolve(mod, "FPDF_RenderPageBitmap", api.RenderPageBitmap) &&
            Resolve(mod, "FPDF_GetLastError", api.GetLastError);

        if (!ok) {
            FreeLibrary(mod);
            g_initError = "pdfium.dll loaded but exports look wrong";
            continue;
        }

        // Optional features. Existing memory-based rendering remains available
        // when a different PDFium build lacks the custom-input API.
        Resolve(mod, "FPDF_LoadCustomDocument", api.LoadCustomDocument);
        Resolve(mod, "FPDFPage_CountObjects", api.PageCountObjects);
        Resolve(mod, "FPDFPage_GetObject", api.PageGetObject);
        Resolve(mod, "FPDFPageObj_GetBounds", api.PageObjGetBounds);

        api.InitLibrary();
        g_api = api;
        g_initError.clear();
        return;
    }

    if (g_initError == "not initialized") g_initError = "pdfium.dll not found";
}

bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > (512ll << 20)) {
        CloseHandle(file);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    DWORD got = 0;
    const BOOL ok = ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(file);
    return ok && got == out.size();
}

struct DocGuard {
    FPDF_DOCUMENT doc = nullptr;
    ~DocGuard() {
        if (doc && g_api.CloseDocument) g_api.CloseDocument(doc);
    }
};

struct PageGuard {
    FPDF_PAGE page = nullptr;
    ~PageGuard() {
        if (page && g_api.ClosePage) g_api.ClosePage(page);
    }
};

}  // namespace

void PdfSetLibraryDirectory(const std::wstring& dir) {
    g_libraryDir = dir;
}

bool PdfInitialize(std::string* error) {
    std::call_once(g_initOnce, DoInit);
    if (!g_api.module) {
        if (error) *error = g_initError;
        return false;
    }
    return true;
}

bool PdfIsAvailable() { return g_api.module != nullptr; }

bool LooksLikePdf(const uint8_t* data, size_t size) {
    if (!data || size < 5) return false;
    // PDF 允许文件头前有少量垃圾字节，但实践中 %PDF- 就在开头
    return std::memcmp(data, "%PDF-", 5) == 0;
}

bool LooksLikeIllustrator(const uint8_t* data, size_t size) {
    if (!data || size == 0) return false;
    // XMP 在文件开头附近，私有数据段可能靠后；扫前 4MB 足够覆盖两种情况
    const size_t limit = (size < (4u << 20)) ? size : (4u << 20);
    static const char kMarkers[][20] = {"Adobe Illustrator", "AIPrivateData"};
    for (const auto& marker : kMarkers) {
        const size_t n = std::strlen(marker);
        if (n == 0 || limit < n) continue;
        for (size_t i = 0; i + n <= limit; ++i) {
            if (data[i] == static_cast<uint8_t>(marker[0]) &&
                std::memcmp(data + i, marker, n) == 0) {
                return true;
            }
        }
    }
    return false;
}

bool PdfGetInfo(const std::wstring& path, PdfPageInfo& info, std::string* error) {
    info = PdfPageInfo{};
    std::vector<uint8_t> data;
    if (!ReadWholeFile(path, data)) {
        if (error) *error = "cannot read file";
        return false;
    }
    return PdfGetInfoFromMemory(data.data(), data.size(), info, error);
}

bool PdfGetInfoFromMemory(const uint8_t* data, size_t size, PdfPageInfo& info,
                          std::string* error) {
    info = PdfPageInfo{};
    if (!data || size == 0) {
        if (error) *error = "empty input";
        return false;
    }
    if (!PdfInitialize(error)) return false;

    AcquireSRWLockExclusive(&g_renderLock);
    struct Unlock {
        SRWLOCK* l;
        ~Unlock() { ReleaseSRWLockExclusive(l); }
    } unlock{&g_renderLock};

    DocGuard guard;
    guard.doc = g_api.LoadMemDocument(data, static_cast<int>(size), nullptr);
    if (!guard.doc) {
        if (error) *error = "pdfium cannot parse this document";
        return false;
    }

    info.pageCount = g_api.GetPageCount(guard.doc);
    if (info.pageCount <= 0) {
        if (error) *error = "document has no pages";
        return false;
    }

    FS_SIZEF pageSize{};
    if (g_api.GetPageSizeByIndexF(guard.doc, 0, &pageSize) && pageSize.width > 0 &&
        pageSize.height > 0) {
        info.widthPt = pageSize.width;
        info.heightPt = pageSize.height;
    }
    return true;
}

// 前向声明（实现放在本文件后面）
static PdfRender RenderCore(const uint8_t* data, size_t size, int firstPage, int lastPage,
                            uint32_t targetLongest, bool allPages, int maxPages = 24,
                            FileAccess* access = nullptr);
static bool RenderPagePixels(void* doc, int index, uint32_t width, uint32_t height,
                             std::vector<uint8_t>& out);

// 画板外内容探测：遍历页面对象包围盒，取超出页面的最大值。
// 纯本地计算（PDFium），不依赖 Illustrator —— 原实现要求 AI 正在运行，
// 没装 AI 的机器上这个防呆提示永远不会出现。
bool PdfContentOverflow(const uint8_t* data, size_t size, int pageIndex,
                        double& overflowPt, double& pageLongestPt) {
    overflowPt = 0.0;
    pageLongestPt = 0.0;
    if (!data || size == 0) return false;
    if (!PdfInitialize(nullptr)) return false;
    if (!g_api.PageCountObjects || !g_api.PageGetObject || !g_api.PageObjGetBounds) {
        return false;  // pdfium 版本没有编辑 API，交给调用方回退
    }

    AcquireSRWLockExclusive(&g_renderLock);
    struct Unlock {
        SRWLOCK* l;
        ~Unlock() { ReleaseSRWLockExclusive(l); }
    } unlock{&g_renderLock};

    DocGuard guard;
    guard.doc = g_api.LoadMemDocument(data, static_cast<int>(size), nullptr);
    if (!guard.doc) return false;
    const int pages = g_api.GetPageCount(guard.doc);
    if (pages <= 0) return false;

    const int idx = (pageIndex < 0 || pageIndex >= pages) ? 0 : pageIndex;
    FS_SIZEF sz{};
    if (!g_api.GetPageSizeByIndexF(guard.doc, idx, &sz)) return false;
    const double pw = sz.width, ph = sz.height;
    if (pw <= 0.5 || ph <= 0.5) return false;
    pageLongestPt = (pw > ph) ? pw : ph;

    FPDF_PAGE page = g_api.LoadPage(guard.doc, idx);
    if (!page) return false;

    double maxOver = 0.0;
    const int count = g_api.PageCountObjects(page);
    for (int i = 0; i < count; ++i) {
        FPDF_PAGEOBJECT obj = g_api.PageGetObject(page, i);
        if (!obj) continue;
        float l = 0, b = 0, r = 0, t = 0;
        if (!g_api.PageObjGetBounds(obj, &l, &b, &r, &t)) continue;
        // 页面坐标原点在左下；四个方向分别算超出量
        const double o = std::max(std::max(-double(l), -double(b)),
                                  std::max(double(r) - pw, double(t) - ph));
        if (o > maxOver) maxOver = o;
    }
    g_api.ClosePage(page);

    overflowPt = maxOver;
    return true;
}

bool LooksLikeAiStub(const uint8_t* data, size_t size) {
    if (!data || size == 0) return false;

    // 必须先是 AI（否则可能是普通 1 页 PDF，误判会影响正常文件）
    if (!LooksLikeIllustrator(data, size)) return false;

    auto count = [&](const char* needle) -> int {
        const size_t n = std::strlen(needle);
        if (n == 0 || size < n) return 0;
        int c = 0;
        for (size_t i = 0; i + n <= size; ++i) {
            if (data[i] == static_cast<uint8_t>(needle[0]) &&
                std::memcmp(data + i, needle, n) == 0) {
                ++c;
                i += n - 1;
            }
        }
        return c;
    };

    const int pageObjects = count("/Type /Page") + count("/Type/Page") -
                            count("/Type /Pages") - count("/Type/Pages");
    if (pageObjects != 1) return false;  // 多页 = 正常的多画板文件

    const int forms = count("/Subtype /Form") + count("/Subtype/Form");
    const int images = count("/Subtype /Image") + count("/Subtype/Image");
    const int fonts = count("/Type /Font") + count("/Type/Font");

    return forms >= 1 && images == 0 && fonts >= 4;
}

PdfRender PdfRenderPage(const std::wstring& path, int pageIndex, uint32_t targetLongest) {
    std::vector<uint8_t> data;
    if (!ReadWholeFile(path, data)) {
        PdfRender result;
        result.error = PdfInitialize() ? "cannot read file" : g_initError;
        return result;
    }
    return PdfRenderPageFromMemory(data.data(), data.size(), pageIndex, targetLongest);
}

PdfRender PdfRenderAllPages(const std::wstring& path, uint32_t targetLongest, int maxPages) {
    std::vector<uint8_t> data;
    if (!ReadWholeFile(path, data)) {
        PdfRender result;
        result.error = PdfInitialize() ? "cannot read file" : g_initError;
        return result;
    }
    return PdfRenderAllPagesFromMemory(data.data(), data.size(), targetLongest, maxPages);
}

PdfRender PdfRenderPageFromMemory(const uint8_t* data, size_t size, int pageIndex,
                                  uint32_t targetLongest) {
    // pageIndex < 0 -> 交给拼合路径
    if (pageIndex < 0) return PdfRenderAllPagesFromMemory(data, size, targetLongest, 24);
    return RenderCore(data, size, pageIndex, pageIndex, targetLongest, false);
}

PdfRender PdfRenderAllPagesFromMemory(const uint8_t* data, size_t size, uint32_t targetLongest,
                                      int maxPages) {
    return RenderCore(data, size, 0, -1, targetLongest, true, maxPages);
}

PdfRender PdfRenderFromSource(const v233_source& source, uint32_t size, int pageIndex,
                              uint32_t targetLongest, int maxPages) {
    // PDFium borrows the callbacks until CloseDocument. RenderCore closes it
    // before this stack frame goes away. The host validates every range.
    auto reader = source;
    FileAccess access{size, [](void* user, unsigned long offset, unsigned char* dest,
                               unsigned long bytes) -> int {
        const auto& input = *static_cast<const v233_source*>(user);
        return input.read_at(input.user, offset, dest, bytes);
    }, &reader};
    return RenderCore(nullptr, size, pageIndex, pageIndex, targetLongest,
                      pageIndex < 0, maxPages, &access);
}

// first/last 指定页范围；allPages=true 时拼成网格
static PdfRender RenderCore(const uint8_t* data, size_t size, int firstPage, int lastPage,
                            uint32_t targetLongest, bool allPages, int maxPages, FileAccess* access) {
    PdfRender result;
    if ((!data && !access) || size == 0) {
        result.error = "empty input";
        return result;
    }
    if (!PdfInitialize(&result.error)) return result;

    AcquireSRWLockExclusive(&g_renderLock);
    struct Unlock {
        SRWLOCK* l;
        ~Unlock() { ReleaseSRWLockExclusive(l); }
    } unlock{&g_renderLock};

    DocGuard docGuard;
    if (access) {
        if (!g_api.LoadCustomDocument) {
            result.error = "pdfium does not support custom input";
            return result;
        }
        docGuard.doc = g_api.LoadCustomDocument(access, nullptr);
    } else {
        docGuard.doc = g_api.LoadMemDocument(data, static_cast<int>(size), nullptr);
    }
    if (!docGuard.doc) {
        result.error = "pdfium cannot parse this document";
        return result;
    }

    const int pageCount = g_api.GetPageCount(docGuard.doc);
    result.pageCount = pageCount;
    if (pageCount <= 0) {
        result.error = "document has no pages";
        return result;
    }

    // 决定要渲染哪些页
    int first = 0;
    int count = 1;
    if (allPages) {
        first = 0;
        count = std::min(pageCount, (maxPages > 0) ? maxPages : pageCount);
    } else {
        first = std::clamp(firstPage, 0, pageCount - 1);
        count = 1;
    }

    // 单页：直接占满，不加边距
    if (count == 1) {
        FS_SIZEF pageSize{};
        if (!g_api.GetPageSizeByIndexF(docGuard.doc, first, &pageSize) || pageSize.width <= 0 ||
            pageSize.height <= 0) {
            result.error = "cannot read page size";
            return result;
        }
        const double longest = std::max(pageSize.width, pageSize.height);
        const double scale =
            (targetLongest > 0) ? (static_cast<double>(targetLongest) / longest) : 1.0;
        uint32_t pxW = std::min<uint32_t>(
            8192, static_cast<uint32_t>(std::max(1.0, std::round(pageSize.width * scale))));
        uint32_t pxH = std::min<uint32_t>(
            8192, static_cast<uint32_t>(std::max(1.0, std::round(pageSize.height * scale))));

        if (!RenderPagePixels(docGuard.doc, first, pxW, pxH, result.bgra)) {
            result.error = "cannot render page";
            return result;
        }
        result.width = pxW;
        result.height = pxH;
        result.ok = true;
        return result;
    }

    // ---- 多页 / 多画板：网格拼合 ----
    // 先取所有页尺寸，按"最大页"决定统一缩放，保证每块比例正确又不裁切
    std::vector<FS_SIZEF> sizes(static_cast<size_t>(count));
    double maxW = 0.0, maxH = 0.0;
    for (int i = 0; i < count; ++i) {
        FS_SIZEF s{};
        if (!g_api.GetPageSizeByIndexF(docGuard.doc, first + i, &s) || s.width <= 0 ||
            s.height <= 0) {
            s.width = 100.0f;
            s.height = 100.0f;
        }
        sizes[i] = s;
        maxW = std::max(maxW, static_cast<double>(s.width));
        maxH = std::max(maxH, static_cast<double>(s.height));
    }
    if (maxW <= 0 || maxH <= 0) {
        result.error = "invalid page sizes";
        return result;
    }

    const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
    const int rows = (count + cols - 1) / cols;
    const double gapRatio = 0.05;

    // 画板之间的水平、垂直间距都按短边计算。求缩放时也要用同一间距，
    // 否则非正方形画板按已显示的尺寸再次导出，会多做一次缩小和插值。
    const double gapPt = std::min(maxW, maxH) * gapRatio;
    const double fitW = maxW * cols + gapPt * (cols - 1);
    const double fitH = maxH * rows + gapPt * (rows - 1);
    const double target = (targetLongest > 0) ? static_cast<double>(targetLongest) : 512.0;
    const double scale = target / std::max(fitW, fitH);

    const int cellW = std::max(1, static_cast<int>(std::lround(maxW * scale)));
    const int cellH = std::max(1, static_cast<int>(std::lround(maxH * scale)));
    const int gap = std::max(2, static_cast<int>(std::lround(std::min(cellW, cellH) * gapRatio)));

    const int outW = cols * cellW + (cols - 1) * gap;
    const int outH = rows * cellH + (rows - 1) * gap;
    if (outW <= 0 || outH <= 0 || static_cast<int64_t>(outW) * outH > 64 * 1024 * 1024) {
        result.error = "composite too large";
        return result;
    }

    // 底色用浅灰，这样白色画板之间能看出分界
    result.bgra.assign(static_cast<size_t>(outW) * outH * 4, 0);
    {
        uint32_t* p = reinterpret_cast<uint32_t*>(result.bgra.data());
        const size_t n = static_cast<size_t>(outW) * outH;
        for (size_t i = 0; i < n; ++i) p[i] = 0xFFD8D8D8u;  // BGRA 浅灰，不透明
    }

    for (int i = 0; i < count; ++i) {
        const int col = i % cols;
        const int row = i / cols;

        // 最后一行可能不满：整行水平居中，避免右侧留一个难看的空洞
        const int itemsInRow = std::min(cols, count - row * cols);
        const int rowOffset =
            (cols - itemsInRow) * (cellW + gap) / 2;

        const uint32_t pw = std::max<uint32_t>(
            1, static_cast<uint32_t>(std::lround(sizes[i].width * scale)));
        const uint32_t ph = std::max<uint32_t>(
            1, static_cast<uint32_t>(std::lround(sizes[i].height * scale)));

        std::vector<uint8_t> pagePixels;
        if (!RenderPagePixels(docGuard.doc, first + i, pw, ph, pagePixels)) continue;

        // 页在格子内居中
        const int cellX = col * (cellW + gap) + rowOffset;
        const int cellY = row * (cellH + gap);
        const int dx = cellX + (cellW - static_cast<int>(pw)) / 2;
        const int dy = cellY + (cellH - static_cast<int>(ph)) / 2;

        for (uint32_t y = 0; y < ph; ++y) {
            const int ty = dy + static_cast<int>(y);
            if (ty < 0 || ty >= outH) continue;
            const int copyW = std::min<int>(static_cast<int>(pw), outW - dx);
            if (copyW <= 0) continue;
            const uint8_t* src = pagePixels.data() + static_cast<size_t>(y) * pw * 4;
            uint8_t* dst = result.bgra.data() +
                           (static_cast<size_t>(ty) * outW + static_cast<size_t>(dx)) * 4;
            std::memcpy(dst, src, static_cast<size_t>(copyW) * 4);
        }
    }

    result.width = static_cast<uint32_t>(outW);
    result.height = static_cast<uint32_t>(outH);
    result.ok = true;
    return result;
}

static bool RenderPagePixels(void* doc, int index, uint32_t width, uint32_t height,
                             std::vector<uint8_t>& out) {
    out.assign(static_cast<size_t>(width) * height * 4, 0xFF);  // 白底

    PageGuard pageGuard;
    pageGuard.page = g_api.LoadPage(static_cast<FPDF_DOCUMENT>(doc), index);
    if (!pageGuard.page) return false;

    FPDF_BITMAP bitmap = g_api.BitmapCreateEx(static_cast<int>(width), static_cast<int>(height),
                                              kFPDFBitmapBGRA, out.data(),
                                              static_cast<int>(width * 4));
    if (!bitmap) {
        out.clear();
        return false;
    }
    g_api.RenderPageBitmap(bitmap, pageGuard.page, 0, 0, static_cast<int>(width),
                           static_cast<int>(height), 0, kFPDFAnnot);
    g_api.BitmapDestroy(bitmap);
    return true;
}

// ---------------------------------------------------------------- EPS 预览块

namespace {

int HexVal(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

bool DecodeEpsPreview(const uint8_t* data, size_t size, PdfRender& out) {
    out = PdfRender{};
    if (!data || size == 0) return false;

    // 找 %%BeginPreview: w h depth lines
    const char* kTag = "%%BeginPreview:";
    const size_t tagLen = std::strlen(kTag);
    size_t pos = 0;
    bool found = false;
    long w = 0, h = 0, depth = 0, lines = 0;
    for (size_t i = 0; i + tagLen < size; ++i) {
        if (std::memcmp(data + i, kTag, tagLen) == 0) {
            // data 是原始文件字节、不保证 NUL 终止：直接对 data+i+tagLen 调 sscanf
            // 的 %ld 会一路扫过缓冲区尾。先把参数段拷进本地缓冲再显式终止。
            char header[64];
            const size_t avail = size - (i + tagLen);
            const size_t copyLen = (avail < sizeof(header) - 1) ? avail : sizeof(header) - 1;
            std::memcpy(header, data + i + tagLen, copyLen);
            header[copyLen] = '\0';
            if (std::sscanf(header, "%ld %ld %ld %ld", &w, &h, &depth, &lines) == 4) {
                pos = i;
                found = true;
            }
            break;
        }
    }
    if (!found || w <= 0 || h <= 0 || w > 8192 || h > 8192) return false;
    if (depth != 1 && depth != 8) return false;
    if (lines <= 0 || lines != h) return false;

    size_t p = pos;
    while (p < size && data[p] != '\n') ++p;
    if (p >= size) return false;
    ++p;

    // 每行位字节数必须向上取整：下方像素索引 (x >> 3) 按 ceil(w/8) 取字节，
    // 向下取整会让宽非 8 倍数的 1-bit 预览在缓冲区末尾越界读 1 字节。
    const size_t bytesPerRow = (static_cast<size_t>(w) * static_cast<size_t>(depth) + 7) / 8;
    std::vector<uint8_t> bits(bytesPerRow * static_cast<size_t>(h), 0);

    for (long y = 0; y < h; ++y) {
        // 跳过行首空白
        while (p < size && (data[p] == '\r' || data[p] == '\n' || data[p] == ' ' ||
                            data[p] == '\t')) {
            ++p;
        }
        size_t written = 0;
        while (written < bytesPerRow && p + 1 < size) {
            const int hi = HexVal(data[p]);
            const int lo = HexVal(data[p + 1]);
            if (hi < 0 || lo < 0) break;
            bits[y * bytesPerRow + written] = static_cast<uint8_t>((hi << 4) | lo);
            ++written;
            p += 2;
        }
        if (written < bytesPerRow) return false;
    }

    out.width = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    out.bgra.assign(static_cast<size_t>(w) * h * 4, 0xFF);

    for (long y = 0; y < h; ++y) {
        for (long x = 0; x < w; ++x) {
            uint8_t v;
            if (depth == 1) {
                const uint8_t byte = bits[y * bytesPerRow + (x >> 3)];
                const bool on = (byte >> (7 - (x & 7))) & 1;
                v = on ? 0 : 255;  // 1 = 黑
            } else {
                v = bits[y * bytesPerRow + x];
            }
            const size_t o = (static_cast<size_t>(y) * w + x) * 4;
            out.bgra[o + 0] = v;
            out.bgra[o + 1] = v;
            out.bgra[o + 2] = v;
            out.bgra[o + 3] = 255;
        }
    }

    out.ok = true;
    return true;
}

}  // namespace v233
