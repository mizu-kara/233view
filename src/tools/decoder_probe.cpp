// decoder_probe.cpp — 解码器插件的验证工具
//
// 用法：
//   decoder_probe --list <decoders目录>
//   decoder_probe --decode <decoders目录> <文件> <out.png> [targetLongest] [page]
#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "v233/decoder_registry.h"
#include "v233/pdf.h"
#include "v233/image_wic.h"
#include "v233/image_wic.h"

namespace {

std::wstring DirOf(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : path.substr(0, pos);
}

// 宿主程序所在目录：pdfium.dll 与 233Render.exe 都在这
std::wstring ExeDir() {
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return L"";
    return DirOf(path);
}

bool ReadHead(const std::wstring& path, size_t budget, std::vector<uint8_t>& out,
              uint64_t& fileSize) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    fileSize = static_cast<uint64_t>(size.QuadPart);
    out.resize(static_cast<size_t>(std::min<uint64_t>(fileSize, budget)));
    DWORD got = 0;
    const BOOL ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(f);
    out.resize(ok ? got : 0);
    return ok && got > 0;
}

}  // namespace


// ---------------------------------------------------------------- 缩略图处理器直调
// 绕过资源管理器，直接加载 233View.Thumb.dll 调 IThumbnailProvider。
// 用来区分"是我们的问题"还是"shell 的问题"。
#include <shlobj.h>
#include <thumbcache.h>

namespace {

using DllGetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);

int ThumbTest(const std::wstring& dllPath, const std::wstring& file, UINT cx) {
    const CLSID clsid = {0x7F3B2C91, 0x6E4D, 0x4A85, {0x9C, 0x1E, 0x2B, 0x8D, 0x5F, 0x70, 0xA3, 0xC4}};

    HMODULE mod = LoadLibraryW(dllPath.c_str());
    if (!mod) { wprintf(L"LoadLibrary failed: %lu\n", GetLastError()); return 1; }

    auto getClass = reinterpret_cast<DllGetClassObjectFn>(
        GetProcAddress(mod, "DllGetClassObject"));
    if (!getClass) { wprintf(L"DllGetClassObject missing\n"); return 1; }

    IClassFactory* factory = nullptr;
    HRESULT hr = getClass(clsid, IID_IClassFactory, reinterpret_cast<void**>(&factory));
    wprintf(L"DllGetClassObject hr=0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) return 1;

    IUnknown* unknown = nullptr;
    hr = factory->CreateInstance(nullptr, IID_IUnknown, reinterpret_cast<void**>(&unknown));
    factory->Release();
    wprintf(L"CreateInstance    hr=0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr)) return 1;

    // 先试路径初始化
    IInitializeWithFile* withFile = nullptr;
    hr = unknown->QueryInterface(IID_PPV_ARGS(&withFile));
    wprintf(L"IInitializeWithFile %s\n", SUCCEEDED(hr) ? L"supported" : L"NOT supported");
    if (SUCCEEDED(hr)) {
        hr = withFile->Initialize(file.c_str(), STGM_READ);
        wprintf(L"  Initialize(path) hr=0x%08X\n", static_cast<unsigned>(hr));
        withFile->Release();
    }

    IThumbnailProvider* thumb = nullptr;
    hr = unknown->QueryInterface(IID_PPV_ARGS(&thumb));
    if (FAILED(hr)) { wprintf(L"IThumbnailProvider missing\n"); return 1; }

    HBITMAP bmp = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
    hr = thumb->GetThumbnail(cx, &bmp, &alpha);
    wprintf(L"GetThumbnail(%u) hr=0x%08X  bmp=%p\n", cx, static_cast<unsigned>(hr), bmp);
    if (bmp) {
        BITMAP b{};
        GetObject(bmp, sizeof(b), &b);
        wprintf(L"  %ld x %ld\n", b.bmWidth, b.bmHeight);

        // 存一份 PNG：只看 hr 和尺寸无法区分「我们渲染的 3D」与
        // 「Windows 通用图标」，必须看图（之前正是被通用图标骗过）。
        const int w = b.bmWidth, h = std::abs(b.bmHeight);
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;  // 自顶向下
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC dc = GetDC(nullptr);
        const int got = GetDIBits(dc, bmp, 0, UINT(h), rgba.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        if (got) {
            // GetDIBits 给的是 BGRA，SavePng 要 RGBA
            for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
                std::swap(rgba[i + 0], rgba[i + 2]);
                // 位图里 alpha 常为 0，补成不透明
                if (rgba[i + 3] == 0) rgba[i + 3] = 255;
            }
            std::wstring outPng = file;
            const size_t dot = outPng.find_last_of(L'.');
            if (dot != std::wstring::npos) outPng = outPng.substr(0, dot);
            outPng += L"." + std::to_wstring(cx) + L".png";
            if (v233::SavePng(rgba.data(), uint32_t(w), uint32_t(h), outPng)) {
                wprintf(L"  saved: %s\n", outPng.c_str());
            }
        }
        DeleteObject(bmp);
    }
    thumb->Release();
    unknown->Release();
    return SUCCEEDED(hr) ? 0 : 2;
}

}  // namespace
int wmain(int argc, wchar_t** argv) {

    if (argc < 3) {
        std::printf("usage:\n  decoder_probe --list <dir>\n"
                    "  decoder_probe --decode <dir> <file> <out.png> [target] [page]\n"
                    "  decoder_probe --thumb <dll> <file> <cx>\n");
        return 1;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // 直调缩略图处理器：decoder_probe --thumb <dll> <file> <cx>
    // 必须放在 CoInitializeEx 之后 —— 插件解内嵌缩略图要走 WIC，需要 COM。
    if (argc >= 5 && std::wstring(argv[1]) == L"--thumb") {
        return ThumbTest(argv[2], argv[3], static_cast<UINT>(_wtoi(argv[4])));
    }

    const std::wstring mode = argv[1];
    const std::wstring dir = argv[2];

    // 必须在插件初始化之前设：PdfInitialize 全进程只做一次，
    // 一旦按 exe 目录（build\）找过并失败，后面再设就晚了。
    // pdfium.dll 通常和解码器目录同级（dist\pdfium.dll 与 dist\decoders\)。
    {
        // 必须传绝对路径：PdfInitialize 用 LoadLibraryW 时相对路径的
        // 解析基准是当前工作目录，与 exe 目录不一定相同。
        wchar_t absDir[MAX_PATH] = {0};
        const std::wstring parent = DirOf(dir);
        if (!parent.empty() && GetFullPathNameW(parent.c_str(), MAX_PATH, absDir, nullptr) > 0) {
            v233::PdfSetLibraryDirectory(absDir);
        }
    }
    v233::plugin::Initialize(dir);
    const auto& all = v233::plugin::All();
    const auto& fails = v233::plugin::Failures();

    std::printf("decoder dir : %ls\n", dir.c_str());
    std::printf("loaded      : %zu\n", all.size());
    for (const auto& d : all) {
        std::printf("  - id=%-6s ext=%-24s  %s\n", d.api->id, d.api->extensions,
                    d.api->display_name);
    }
    if (!fails.empty()) {
        std::printf("failed      : %zu\n", fails.size());
        for (const auto& f : fails) std::printf("  ! %ls\n", f.c_str());
    }
    std::printf("extensions  : %ls\n", v233::plugin::AllExtensions().c_str());

    if (mode == L"--list") {
        CoUninitialize();
        return all.empty() ? 2 : 0;
    }

    if (argc < 5) {
        std::printf("missing args\n");
        CoUninitialize();
        return 1;
    }

    const std::wstring file = argv[3];
    const std::wstring outPng = argv[4];
    const uint32_t target = (argc > 5) ? static_cast<uint32_t>(_wtoi(argv[5])) : 0;
    const int32_t page = (argc > 6) ? _wtoi(argv[6]) : 0;

    // 复现真实宿主形态：Explorer 走 IStream 时没有路径，只有一段头部数据
    bool noPath = false;
    size_t headKb = 8u * 1024;  // 默认 8MB
    for (int i = 1; i + 1 < argc; ++i) {
        if (_wcsicmp(argv[i], L"--nopath") == 0) noPath = true;
        if (_wcsicmp(argv[i], L"--headkb") == 0) headKb = static_cast<size_t>(_wtoi(argv[i + 1]));
    }

    std::vector<uint8_t> head;
    uint64_t fileSize = 0;
    if (!ReadHead(file, headKb << 10, head, fileSize)) {
        std::printf("cannot read %ls\n", file.c_str());
        CoUninitialize();
        return 3;
    }
    std::printf("head        : %zu bytes (of %llu), path=%s\n", head.size(),
                static_cast<unsigned long long>(fileSize), noPath ? "no" : "yes");

    // 与缩略图宿主保持一致：有路径时按扩展名优先，回退 head 嗅探。
    // （只按 head 的话 OBJ 和二进制 STL 永远选不中，测试结论会失真。）
    const v233_decoder_v1* dec = v233::plugin::PickForPath(
        noPath ? nullptr : file.c_str(), head.data(), head.size());
    if (!dec) {
        std::printf("no decoder claims this file\n");
        CoUninitialize();
        return 4;
    }
    std::printf("picked      : %s\n", dec->id);

    v233::plugin::InvokeContext ctx;
    ctx.path = noPath ? L"" : file;
    ctx.head = head.data();
    ctx.headSize = head.size();
    ctx.fileSize = fileSize;
    // appDir 是插件用来定位 pdfium.dll 等依赖的目录（插件内部会调
    // PdfSetLibraryDirectory）。这里必须给"解码器目录的父目录"（dist\），
    // 而不是本 exe 所在目录（build\）—— 后者没有 pdfium.dll，
    // 所有 PDF/AI 都会报 "pdfium.dll not found"。
    // 注意：core 编了两份（/MT 给插件、/MD 给看图器），g_libraryDir 是各自独立的，
    // 所以在 probe 里调 PdfSetLibraryDirectory 对插件无效，必须靠 appDir 传进去。
    const std::wstring pdfiumDir = DirOf(dir);
    ctx.appDir = pdfiumDir.empty() ? ExeDir() : pdfiumDir;
    ctx.page = page;
    ctx.targetLongest = target;

    LARGE_INTEGER t0{}, t1{}, freq{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    v233_result r = v233::plugin::Invoke(dec, ctx);

    // 插件说"要完整数据"就重试一次（真实宿主也是这套协议）
    if (r.status == V233_ERR_NEED_MORE) {
        v233::plugin::Release(r);
        std::vector<uint8_t> whole;
        uint64_t sz = 0;
        if (ReadHead(file, SIZE_MAX, whole, sz)) {
            ctx.head = whole.data();
            ctx.headSize = whole.size();
            std::printf("retry       : 已读入完整文件 (%zu 字节)\n", whole.size());
            r = v233::plugin::Invoke(dec, ctx);
        }
    }

    QueryPerformanceCounter(&t1);
    const double ms = (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;

    std::printf("status      : %d  (%.2f ms)\n", static_cast<int>(r.status), ms);
    if (r.status != V233_OK) {
        std::printf("error       : %s\n", r.error);
        v233::plugin::Release(r);
        CoUninitialize();
        return 5;
    }

    std::printf("image       : %u x %u  stride=%u\n", r.image.width, r.image.height,
                r.image.stride);
    std::printf("format      : %s  color=%s  depth=%d  layers=%d  pages=%d  index=%d\n",
                r.format, r.color_mode, r.bit_depth, r.layer_count, r.page_count, r.page_index);
    if (r.note[0]) std::printf("note        : %s\n", r.note);

    // 预乘 BGRA -> 直通 RGBA 存 PNG（不透明时无损）
    const size_t count = static_cast<size_t>(r.image.width) * r.image.height;
    std::vector<uint8_t> rgba(count * 4);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t a = r.image.pixels[i * 4 + 3];
        const uint8_t b = r.image.pixels[i * 4 + 0];
        const uint8_t g = r.image.pixels[i * 4 + 1];
        const uint8_t rr = r.image.pixels[i * 4 + 2];
        if (a == 0) {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0;
        } else {
            rgba[i * 4 + 0] = static_cast<uint8_t>(std::min<uint32_t>(255, rr * 255u / a));
            rgba[i * 4 + 1] = static_cast<uint8_t>(std::min<uint32_t>(255, g * 255u / a));
            rgba[i * 4 + 2] = static_cast<uint8_t>(std::min<uint32_t>(255, b * 255u / a));
        }
        rgba[i * 4 + 3] = static_cast<uint8_t>(a);
    }
    const bool saved = v233::SavePng(rgba.data(), r.image.width, r.image.height, outPng);
    std::printf("saved       : %s\n", saved ? "OK" : "FAILED");

    v233::plugin::Release(r);
    CoUninitialize();
    return saved ? 0 : 6;
}
