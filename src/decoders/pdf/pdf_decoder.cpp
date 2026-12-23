// pdf_decoder.cpp — PDF / AI / EPS 解码器插件
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "v233_decoder.h"

#include "v233/ai_convert.h"
#include "v233/pdf.h"

namespace {

constexpr uint64_t kMaxFileBytes = 512ull << 20;   // 单文件上限
constexpr uint32_t kTileMaxPages = 24;
constexpr int kConvertTimeoutMs = 20000;

void SetError(v233_result* out, const char* msg) {
    if (out) std::snprintf(out->error, sizeof(out->error), "%s", msg ? msg : "");
}

void CopyString(char* dst, size_t cap, const char* src) {
    if (dst && cap) std::snprintf(dst, cap, "%s", src ? src : "");
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 ||
        static_cast<uint64_t>(size.QuadPart) > kMaxFileBytes) {
        CloseHandle(f);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    DWORD got = 0;
    const BOOL ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(f);
    if (!ok || got != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

// 把 BGRA 不透明位图交给宿主（alpha=255 时预乘 == 直通）
uint8_t* EmitBgra(const std::vector<uint8_t>& src, uint32_t w, uint32_t h,
                  void* (*alloc)(void*, size_t)) {
    if (!alloc || w == 0 || h == 0) return nullptr;
    const size_t bytes = static_cast<size_t>(w) * h * 4;
    if (src.size() < bytes) return nullptr;
    auto* out = static_cast<uint8_t*>(alloc(nullptr, bytes));
    if (!out) return nullptr;
    std::memcpy(out, src.data(), bytes);
    return out;
}

int32_t Probe(const uint8_t* head, size_t n) {
    if (!head || n < 5) return 0;
    if (std::memcmp(head, "%PDF-", 5) == 0) return 100;
    // EPS / 老式 PostScript：只有带预览块时才认
    if (n >= 4 && std::memcmp(head, "%!PS", 4) == 0) return 60;
    return 0;
}

// 把"没有路径"的情况落到临时文件（Illustrator 转换需要真实路径）
bool Materialize(const v233_request* req, const std::vector<uint8_t>& data, std::wstring& outPath,
                 bool& needCleanup) {
    needCleanup = false;
    if (req->path) {
        outPath = req->path;
        return true;
    }
    wchar_t dir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, dir) == 0) return false;
    outPath = std::wstring(dir) + L"v233-vector-src.bin";
    HANDLE f = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(f, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(f);
    if (written != data.size()) {
        DeleteFileW(outPath.c_str());
        return false;
    }
    needCleanup = true;
    return true;
}

}  // namespace

static v233_status DecodeImpl(const v233_request* req, v233_result* out, const v233_source* source) {
    if (!req || !out || !req->alloc) {
        SetError(out, "invalid request");
        return V233_ERR_INTERNAL;
    }
    out->status = V233_ERR_INTERNAL;
    out->page_count = 1;
    out->page_index = 0;

    // pdfium.dll 在宿主目录（插件自己住在 decoders/ 子目录里）。
    // 加载 DLL 时 Windows 不搜索"加载者自己的目录"，所以必须显式告诉封装层。
    if (req->app_dir) {
        v233::PdfSetLibraryDirectory(req->app_dir);
    }

    // ---- EPS：只解析内嵌预览块，不需要完整文件 ----
    if (req->head && req->head_size >= 4 && std::memcmp(req->head, "%!PS", 4) == 0) {
        v233::PdfRender eps;
        if (!v233::DecodeEpsPreview(req->head, req->head_size, eps)) {
            SetError(out, "EPS 无内嵌预览块");
            return V233_ERR_FORMAT;
        }
        uint8_t* px = EmitBgra(eps.bgra, eps.width, eps.height, req->alloc);
        if (!px) return V233_ERR_OOM;
        CopyString(out->format, sizeof(out->format), "EPS");
        out->image.width = eps.width;
        out->image.height = eps.height;
        out->image.stride = eps.width * 4;
        out->image.pixels = px;
        out->status = V233_OK;
        return V233_OK;
    }

    // PDFium can request only the ranges it needs. Keep the same format
    // detection window and absolute size limit as the memory decoder.
    std::vector<uint8_t> data;
    const uint8_t* probe = req->head;
    size_t probeSize = req->head_size;
    if (req->file_size > kMaxFileBytes) {
        SetError(out, "文件过大");
        return V233_ERR_TOO_LARGE;
    }
    if (!source && req->path) {
        if (!ReadFileBytes(req->path, data)) {
            SetError(out, "无法读取文件");
            return V233_ERR_IO;
        }
        probe = data.data();
        probeSize = data.size();
    } else if (!source && probeSize < req->file_size) {
        SetError(out, "需要完整文件数据");
        return V233_ERR_NEED_MORE;
    }

    if (!v233::LooksLikePdf(probe, probeSize)) {
        SetError(out, "不是 PDF 结构");
        return V233_ERR_FORMAT;
    }

    const bool isAi = v233::LooksLikeIllustrator(probe, probeSize);

    // ---- 未勾"创建 PDF 兼容文件"的 AI ----
    // 这里**绝不**调用 Illustrator：COM 自动化会让 Adobe 弹出订阅授权校验，
    // 浏览一个文件不该惊动授权系统。缩略图直接降级成格式图标，
    // 看图器那边会给用户明确的处理提示。
    if ((!source || probeSize == req->file_size) && v233::LooksLikeAiStub(probe, probeSize)) {
        SetError(out,
                 "此 .ai 保存时未勾选「创建 PDF 兼容文件」，无法自动预览。"
                 "用 Illustrator 重新保存并勾选该选项即可");
        return V233_ERR_UNAVAILABLE;
    }

    // ---- 渲染 ----
    const uint32_t target = req->target_longest;
    v233::PdfRender rendered;
    if (source) {
        const int page = req->page < 0 && !isAi ? 0 : req->page;
        rendered = v233::PdfRenderFromSource(*source, static_cast<uint32_t>(req->file_size),
                                              page, target, kTileMaxPages);
    } else if (isAi && req->page < 0) {
        rendered = v233::PdfRenderAllPagesFromMemory(probe, probeSize, target,
                                                      kTileMaxPages);
    } else {
        const int page = (req->page < 0) ? 0 : req->page;
        rendered = v233::PdfRenderPageFromMemory(probe, probeSize, page, target);
    }

    if (!rendered.ok) {
        SetError(out, rendered.error.empty() ? "渲染失败" : rendered.error.c_str());
        return rendered.error.find("pdfium") != std::string::npos ? V233_ERR_UNAVAILABLE
                                                                  : V233_ERR_FORMAT;
    }

    uint8_t* px = EmitBgra(rendered.bgra, rendered.width, rendered.height, req->alloc);
    if (!px) return V233_ERR_OOM;

    CopyString(out->format, sizeof(out->format), isAi ? "AI" : "PDF");
    out->image.width = rendered.width;
    out->image.height = rendered.height;
    out->image.stride = rendered.width * 4;
    out->image.pixels = px;
    out->page_count = rendered.pageCount > 0 ? rendered.pageCount : 1;
    out->page_index = (isAi && req->page < 0 && rendered.pageCount > 1) ? -1
                                                                       : ((req->page < 0) ? 0 : req->page);
    out->is_artboard_overview = (out->page_index < 0) ? 1 : 0;
    out->status = V233_OK;
    return V233_OK;
}

static v233_status Decode(const v233_request* req, v233_result* out) {
    return DecodeImpl(req, out, nullptr);
}

static v233_status DecodeStream(const v233_request* req, const v233_source* source, v233_result* out) {
    try {
        return DecodeImpl(req, out, source);
    } catch (const std::bad_alloc&) { return V233_ERR_OOM; }
      catch (...) { return V233_ERR_INTERNAL; }
}

static const v233_decoder_v1 kDecoder = {
    V233_DECODER_ABI,
    sizeof(v233_decoder_v1),
    "pdf",
    "PDF / Illustrator / EPS",
    "pdf;ai;eps",
    &Probe,
    &Decode,
    &DecodeStream,
};

extern "C" __declspec(dllexport) const v233_decoder_v1* v233_decoder_entry(void) {
    return &kDecoder;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(inst);
    return TRUE;
}
