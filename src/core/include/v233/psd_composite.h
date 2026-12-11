// psd_composite.h — 解码 PSD/PSB 的合并图像（文件末尾的 Image Data）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "v233/psd.h"

namespace v233 {

// 8 位 RGBA，直通 alpha（非预乘）
struct Image8 {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4

    bool valid() const {
        return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * height * 4;
    }
};

struct CompositeResult {
    bool ok = false;
    Image8 image;
    std::string error;

    // 诊断信息
    uint16_t compression = 0xFFFF;
    bool usedIcc = false;
    bool hasAlpha = false;
    uint32_t decodeMs = 0;

    // 超出这些限制时拒绝解码，保护 explorer
    static constexpr uint64_t kMaxPixels = 400ull * 1000 * 1000;   // 4 亿像素
    static constexpr uint64_t kMaxBytes = 2ull * 1024 * 1024 * 1024;  // 2GB 中间缓冲
};

struct CompositeOptions {
    // 展示用降采样步长：2 表示每 2 个像素取 1 个（宽高各减半）。0 或 1 = 原始分辨率。
    // 看图器面对超大图时用它换取交互速度；缩略图不需要（本来就要缩）。
    uint32_t decodeStep = 1;
};

// 全局开关：是否允许合并图解码使用多线程（默认开）。
// 缩略图扩展跑在 dllhost.exe 里、现在又是在插件 DLL 内部调用，
// 从这种环境批量创建线程既不划算也不够稳；缩略图尺寸小，单线程足够。
void SetCompositeParallel(bool enabled);

// 解码合并图像为 sRGB RGBA8。
// 走 Photoshop 保存的最终合成结果，因此颜色与 PS 一致（含调整层、文字、智能对象）。
CompositeResult DecodeComposite(const std::wstring& path, const PsdInfo& info,
                                const CompositeOptions& options = {});

CompositeResult DecodeCompositeFromMemory(const uint8_t* data, size_t size, const PsdInfo& info,
                                          const CompositeOptions& options = {});

}  // namespace v233
