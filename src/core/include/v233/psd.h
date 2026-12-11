// psd.h — PSD/PSB 解析（只做缩略图与元数据，不解图层）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace v233 {

// PSD 色彩模式
enum class ColorMode : uint16_t {
    Bitmap = 0,
    Grayscale = 1,
    Indexed = 2,
    RGB = 3,
    CMYK = 4,
    Multichannel = 7,
    Duotone = 8,
    Lab = 9,
};

struct PsdInfo {
    bool ok = false;
    bool isPsb = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t channels = 0;
    uint16_t depth = 0;       // 1 / 8 / 16 / 32
    ColorMode colorMode = ColorMode::RGB;
    int32_t layerCount = 0;   // 负数 → 首个 alpha 通道表示透明
    double dpiX = 72.0;
    double dpiY = 72.0;

    // Image Resource 0x0409 / 0x040C
    bool hasThumbnail = false;
    uint16_t thumbWidth = 0;
    uint16_t thumbHeight = 0;
    uint32_t thumbFormat = 0;      // 1 = JPEG, 0 = RGB 原始
    std::vector<uint8_t> thumbnail; // JPEG 字节流或 RGB 原始数据

    // Image Resource 0x040F
    std::vector<uint8_t> iccProfile;

    // Color Mode Data：Indexed 模式的 768 字节调色板（RGB 三元组）
    std::vector<uint8_t> paletteRgb;
    // Color Mode Data：Duotone 参数（一般无用，仅保留）
    std::vector<uint8_t> duotoneInfo;

    // 合并图像（文件末尾）
    uint64_t compositeOffset = 0;
    uint16_t compositeCompression = 0xFFFF;

    // Image Resource 0x0421
    bool hasLayers = false;

    // 解析时因为缓冲区不足被截断（只读了文件头部）。
    // 这种情况下 compositeOffset 可能不准，调用方应改用完整文件重新解析。
    bool truncated = false;

    std::string error;
};

// 解析 PSD/PSB 头部、图像资源与合并图像位置。
// 只读取文件首尾少量数据，不加载图层，450MB 文件也在毫秒级完成。
bool ParsePsd(const std::wstring& path, PsdInfo& info);

// 供内存缓冲区解析（文件流回退路径）
bool ParsePsdFromMemory(const uint8_t* data, size_t size, PsdInfo& info);

// 判断缓冲区是否是 PSD/PSB
bool LooksLikePsd(const uint8_t* data, size_t size);

}  // namespace v233
