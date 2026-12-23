// psd_decoder.cpp — PSD / PSB 解码器插件
//
// 原来散在宿主里的三级缩略图策略（内嵌图 / 合并图 / 内嵌图放大）整体搬到这里，
// 因为那是 PSD 自身的知识，宿主不该知道。
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "v233_decoder.h"
#include "psd_stream.h"

#include "v233/image_wic.h"
#include "v233/psd.h"
#include "v233/psd_composite.h"

namespace {

constexpr uint64_t kMaxPixels = 400ull * 1000 * 1000;
// 超过这个像素数就按 8192 长边降采样（保护内存，等效原来的 decodeStep）
constexpr uint64_t kFullQualityPixels = 40ull * 1000 * 1000;
constexpr uint32_t kMaxDim = 8192;

void SetError(v233_result* out, const char* msg) {
    if (!out) return;
    std::snprintf(out->error, sizeof(out->error), "%s", msg ? msg : "");
}

void CopyString(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    std::snprintf(dst, cap, "%s", src ? src : "");
}

const char* ModeName(v233::ColorMode m) {
    switch (m) {
        case v233::ColorMode::Bitmap: return "Bitmap";
        case v233::ColorMode::Grayscale: return "Gray";
        case v233::ColorMode::Indexed: return "Indexed";
        case v233::ColorMode::RGB: return "RGB";
        case v233::ColorMode::CMYK: return "CMYK";
        case v233::ColorMode::Multichannel: return "MultiChannel";
        case v233::ColorMode::Duotone: return "Duotone";
        case v233::ColorMode::Lab: return "Lab";
    }
    return "?";
}

// RGBA（直通 alpha）→ BGRA 预乘。ABI 约定输出预乘，两个消费端都不用再转。
uint8_t* ToPremulBgra(const uint8_t* rgba, uint32_t w, uint32_t h,
                      void* (*alloc)(void*, size_t)) {
    if (!rgba || w == 0 || h == 0 || !alloc) return nullptr;
    const size_t bytes = static_cast<size_t>(w) * h * 4;
    auto* out = static_cast<uint8_t*>(alloc(nullptr, bytes));
    if (!out) return nullptr;

    const size_t count = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t a = rgba[i * 4 + 3];
        out[i * 4 + 0] = static_cast<uint8_t>((rgba[i * 4 + 2] * a + 127) / 255);
        out[i * 4 + 1] = static_cast<uint8_t>((rgba[i * 4 + 1] * a + 127) / 255);
        out[i * 4 + 2] = static_cast<uint8_t>((rgba[i * 4 + 0] * a + 127) / 255);
        out[i * 4 + 3] = static_cast<uint8_t>(a);
    }
    return out;
}

// 把 v233::Bitmap32（已是 BGRA 预乘）拷进 ABI 缓冲区
uint8_t* CopyBitmap32(const v233::Bitmap32& bmp, void* (*alloc)(void*, size_t)) {
    if (!bmp.valid() || !alloc) return nullptr;
    auto* out = static_cast<uint8_t*>(alloc(nullptr, bmp.pixels.size()));
    if (!out) return nullptr;
    std::memcpy(out, bmp.pixels.data(), bmp.pixels.size());
    return out;
}

int32_t Probe(const uint8_t* head, size_t n) {
    if (!head || n < 26) return 0;
    if (std::memcmp(head, "8BPS", 4) != 0) return 0;
    // 版本号只能是 1 或 2
    const uint16_t version = static_cast<uint16_t>((head[4] << 8) | head[5]);
    return (version == 1 || version == 2) ? 100 : 0;
}

}  // namespace

static v233_status DecodeImpl(const v233_request* req, v233_result* out, const v233_source* source) {
    if (!req || !out || !req->alloc) {
        SetError(out, "invalid request");
        return V233_ERR_INTERNAL;
    }

    out->status = V233_ERR_INTERNAL;
    CopyString(out->format, sizeof(out->format), "PSD");
    out->page_count = 1;
    out->page_index = 0;

    // ---- 1. 解析头部与资源 ----
    // 有路径时优先按路径解析：会 mmap 整个文件，Image Resources 再大也不会被截断。
    // 只有走 IStream 时退回头部数据，并用 truncated 标记判断偏移是否可信。
    v233::PsdInfo info;
    bool parsed = false;
    if (source) {
        parsed = psd_stream::Metadata(*req, *source, info);
        if (!parsed) source = nullptr;
    }
    if (!parsed && req->path) {
        parsed = v233::ParsePsd(req->path, info);
    }
    if (!parsed && req->head && req->head_size >= 26) {
        parsed = v233::ParsePsdFromMemory(req->head, req->head_size, info);
    }
    if (!parsed) {
        SetError(out, info.error.empty() ? "not a valid PSD" : info.error.c_str());
        return V233_ERR_FORMAT;
    }

    CopyString(out->format, sizeof(out->format), info.isPsb ? "PSB" : "PSD");
    CopyString(out->color_mode, sizeof(out->color_mode), ModeName(info.colorMode));
    out->bit_depth = info.depth;
    out->layer_count = info.layerCount < 0 ? -info.layerCount : info.layerCount;

    const uint64_t pixels = static_cast<uint64_t>(info.width) * info.height;
    if (pixels == 0 || pixels > kMaxPixels) {
        SetError(out, "image too large");
        return V233_ERR_TOO_LARGE;
    }

    const bool hasInline = info.hasThumbnail && !info.thumbnail.empty();
    const uint32_t target = req->target_longest;

    // 缩略图（target > 0）在 dllhost 里跑：单线程更稳，尺寸小也不慢
    v233::SetCompositeParallel(target == 0);

    // ---- 2. 决定走哪条路 ----
    const bool wantsSmall = (target > 0) && hasInline && target <= info.thumbWidth;

    if (wantsSmall) {
        v233::Bitmap32 bmp;
        if (v233::DecodeToBgra(info.thumbnail.data(), info.thumbnail.size(), target, 0, bmp)) {
            uint8_t* px = CopyBitmap32(bmp, req->alloc);
            if (!px) return V233_ERR_OOM;
            out->image.width = bmp.width;
            out->image.height = bmp.height;
            out->image.stride = bmp.width * 4;
            out->image.pixels = px;
            out->status = V233_OK;
            return V233_OK;
        }
    }

    // 合并图像：优先用完整文件
    bool canComposite = (info.compositeOffset != 0) && (pixels <= kFullQualityPixels * 4);
    v233::CompositeOptions options;
    uint32_t longest = std::max(info.width, info.height);
    uint32_t want = longest;

    if (canComposite) {
        if (target > 0 && target < longest) {
            // 先按约 2 倍目标尺寸解码，最后再双线性缩到精确尺寸。
            // 直接按目标步长抽样会得到 241 这种非整数尺寸，而且边缘没有重采样。
            want = target * 2 < 512 ? 512 : target * 2;
            if (want > longest) want = longest;
        }
        if (pixels > kFullQualityPixels && want > kMaxDim) want = kMaxDim;
        if (want < longest) {
            options.decodeStep = static_cast<uint32_t>((longest + want - 1) / want);
        }
    }

    if (canComposite) {
        v233::CompositeResult comp;
        const bool haveWholeFile =
            req->path || (req->file_size > 0 && req->head_size >= req->file_size);

        if (source) {
            comp = psd_stream::Composite(*req, *source, info, options);
        } else if (req->path) {
            comp = v233::DecodeComposite(req->path, info, options);
        } else if (haveWholeFile) {
            comp = v233::DecodeCompositeFromMemory(req->head, req->head_size, info, options);
        } else {
            // 只有头部数据：要么资源段被截断（偏移不可信），要么合并图在文件末尾够不到
            if (info.truncated) {
                SetError(out, "header truncated, need full file data");
            } else {
                SetError(out, "need full file data");
            }
            return V233_ERR_NEED_MORE;
        }

        if (comp.ok && comp.image.valid()) {
            // 需要精确尺寸时做一次双线性缩放（上一步是整数步长抽样，尺寸不精确）
            uint32_t outW = comp.image.width;
            uint32_t outH = comp.image.height;
            uint8_t* px = nullptr;

            const uint32_t compLongest = std::max(outW, outH);
            if (target > 0 && compLongest > target) {
                const double ratio = static_cast<double>(target) / compLongest;
                const uint32_t dstW = std::max<uint32_t>(1, static_cast<uint32_t>(outW * ratio + 0.5));
                const uint32_t dstH = std::max<uint32_t>(1, static_cast<uint32_t>(outH * ratio + 0.5));
                v233::Bitmap32 scaled;
                if (v233::ResizeRgbaToBgra(comp.image.rgba.data(), outW, outH, dstW, dstH,
                                            scaled)) {
                    px = CopyBitmap32(scaled, req->alloc);
                    outW = dstW;
                    outH = dstH;
                }
            }
            if (!px) {
                px = ToPremulBgra(comp.image.rgba.data(), outW, outH, req->alloc);
            }
            if (!px) return V233_ERR_OOM;
            out->image.width = outW;
            out->image.height = outH;
            out->image.stride = outW * 4;
            out->image.pixels = px;
            // 只有因为"像素太多"而降采样才提示；缩略图按目标尺寸缩小是正常行为，不该报警
            if (pixels > kFullQualityPixels && options.decodeStep > 1) {
                std::snprintf(out->note, sizeof(out->note), "超大图降采样显示（1/%u）",
                              options.decodeStep);
            }
            if (info.colorMode == v233::ColorMode::CMYK && !comp.usedIcc) {
                std::snprintf(out->note, sizeof(out->note), "CMYK 未嵌入 ICC，按 SWOP 近似");
            }
            out->status = V233_OK;
            return V233_OK;
        }
        // 合并图失败，落到内嵌图兜底
    }

    // ---- 3. 兜底：内嵌缩略图放大 ----
    if (hasInline) {
        v233::Bitmap32 bmp;
        if (v233::DecodeToBgra(info.thumbnail.data(), info.thumbnail.size(),
                                target > 0 ? target : 0, 0, bmp)) {
            uint8_t* px = CopyBitmap32(bmp, req->alloc);
            if (!px) return V233_ERR_OOM;
            out->image.width = bmp.width;
            out->image.height = bmp.height;
            out->image.stride = bmp.width * 4;
            out->image.pixels = px;
            CopyString(out->note, sizeof(out->note),
                       "无合并图，显示内嵌缩略图（保存时可能关闭了「最大兼容」）");
            out->status = V233_OK;
            return V233_OK;
        }
    }

    SetError(out, "no usable image data (file may be saved without maximize compatibility)");
    return V233_ERR_FORMAT;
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
    "psd",
    "Photoshop 文档",
    "psd;psb",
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
