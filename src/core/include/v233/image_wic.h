// image_wic.h — 用 Windows 图像组件（WIC）把压缩字节流解成 32 位 BGRA
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace v233 {

struct Bitmap32 {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;  // BGRA，alpha 为预乘（PBGRA）

    bool valid() const { return width > 0 && height > 0 && !pixels.empty(); }
};

// 从内存中的编码图（JPEG/PNG/...）解码，并按需缩放到 targetW / targetH 之内（保持比例）。
// targetW == 0 表示不缩放。
bool DecodeToBgra(const uint8_t* data, size_t size, uint32_t targetW, uint32_t targetH,
                  Bitmap32& out, std::string* error = nullptr,
                  int tiffPage = -1, int* tiffPages = nullptr);

// 生成带 alpha 的 HBITMAP（32bpp，预乘 alpha），调用方负责 DeleteObject。
HBITMAP CreateHBitmap(const Bitmap32& bmp);

// 源像素格式
enum class SrcFormat {
    Rgb24,    // R G B
    Bgr24,    // B G R
    Gray8,    // 单通道
    Cmyk32,   // C M Y K（WIC 原生 GUID_WICPixelFormat32bppCMYK）
};

// 用 WIC 做色彩转换到 sRGB，输出 RGBA8（直通 alpha）。
// iccProfile 非空时按嵌入的 ICC 转换；为空时 CMYK 用 SWOP 近似、Lab 用 D50 公式。
// 这条路径让 CMYK/Lab 文件的颜色与 Photoshop 一致，而不是自己拍脑袋除一下。
bool ConvertToSrgb(const uint8_t* pixels, uint32_t width, uint32_t height, SrcFormat format,
                   const uint8_t* iccProfile, size_t iccSize, std::vector<uint8_t>& rgbaOut);

// WIC 编码 PNG（RGBA8 直通 alpha）。缩略图缓存与自检工具都用它。
bool SavePng(const uint8_t* rgba, uint32_t width, uint32_t height, const std::wstring& path);

// 把 RGBA8 双线性缩放到 dst 尺寸，输出 BGRA（预乘 alpha）的 Bitmap32。
bool ResizeRgbaToBgra(const uint8_t* rgba, uint32_t srcW, uint32_t srcH, uint32_t dstW,
                      uint32_t dstH, Bitmap32& out);

}  // namespace v233
