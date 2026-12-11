// psd_composite.cpp — 解码 PSD/PSB 合并图像（Image Data 段）
//
// 走的是 Photoshop 保存在文件末尾的最终合成结果，所以颜色与 PS 完全一致：
// 调整层、文字、智能对象、图层样式都已经烘进去了，不需要复刻混合模式。
#include "v233/psd_composite.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

#include "v233/image_wic.h"
#include "miniz.h"

namespace v233 {
namespace {

// ---------------------------------------------------------------- 大端游标
class Cursor {
public:
    Cursor(const uint8_t* data, size_t size) : d_(data), n_(size) {}

    bool u8(uint8_t& v) {
        if (p_ + 1 > n_) return false;
        v = d_[p_++];
        return true;
    }
    bool u16(uint16_t& v) {
        if (p_ + 2 > n_) return false;
        v = static_cast<uint16_t>((d_[p_] << 8) | d_[p_ + 1]);
        p_ += 2;
        return true;
    }
    bool u32(uint32_t& v) {
        if (p_ + 4 > n_) return false;
        v = (static_cast<uint32_t>(d_[p_]) << 24) | (static_cast<uint32_t>(d_[p_ + 1]) << 16) |
            (static_cast<uint32_t>(d_[p_ + 2]) << 8) | static_cast<uint32_t>(d_[p_ + 3]);
        p_ += 4;
        return true;
    }
    const uint8_t* ptr() const { return d_ + p_; }
    size_t pos() const { return p_; }
    size_t remaining() const { return n_ - p_; }
    bool skip(size_t k) {
        if (p_ + k > n_) return false;
        p_ += k;
        return true;
    }

private:
    const uint8_t* d_;
    size_t n_;
    size_t p_ = 0;
};

// PackBits（Photoshop RLE）解一行
bool RleRow(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen) {
    size_t si = 0, di = 0;
    while (si < srcLen && di < dstLen) {
        const int8_t n = static_cast<int8_t>(src[si++]);
        if (n >= 0) {
            const size_t count = static_cast<size_t>(n) + 1;
            if (si + count > srcLen) return false;
            const size_t copy = std::min(count, dstLen - di);
            std::memcpy(dst + di, src + si, copy);
            si += count;
            di += copy;
        } else if (n != -128) {
            const size_t count = static_cast<size_t>(1 - static_cast<int>(n));
            if (si >= srcLen) return false;
            const uint8_t value = src[si++];
            const size_t fill = std::min(count, dstLen - di);
            std::memset(dst + di, value, fill);
            di += fill;
        }
        // n == -128 -> no-op
    }
    return di == dstLen;
}

// 每通道每样本字节数
inline size_t BytesPerSample(uint16_t depth) { return depth / 8; }

// 把原始通道字节（大端）转成 16 位归一化样本
void ToSamples16(const uint8_t* src, size_t count, uint16_t depth, std::vector<uint16_t>& out) {
    out.resize(count);
    if (depth == 8) {
        for (size_t i = 0; i < count; ++i) out[i] = static_cast<uint16_t>(src[i] * 257);
    } else if (depth == 16) {
        for (size_t i = 0; i < count; ++i) {
            out[i] = static_cast<uint16_t>((src[i * 2] << 8) | src[i * 2 + 1]);
        }
    } else {  // 32 位 IEEE float，大端
        for (size_t i = 0; i < count; ++i) {
            uint32_t bits = (static_cast<uint32_t>(src[i * 4]) << 24) |
                            (static_cast<uint32_t>(src[i * 4 + 1]) << 16) |
                            (static_cast<uint32_t>(src[i * 4 + 2]) << 8) |
                            static_cast<uint32_t>(src[i * 4 + 3]);
            float f;
            std::memcpy(&f, &bits, sizeof(f));
            if (!(f > 0.0f)) f = 0.0f;   // 含 NaN
            if (f > 1.0f) f = 1.0f;
            out[i] = static_cast<uint16_t>(f * 65535.0f + 0.5f);
        }
    }
}

// 线程并行执行 [0, count)
std::atomic<bool> g_compositeParallel{true};

template <typename Fn>
void ParallelFor(size_t count, Fn fn) {
    if (count == 0) return;
    if (!g_compositeParallel.load(std::memory_order_relaxed)) {
        for (size_t i = 0; i < count; ++i) fn(i);
        return;
    }
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;
    const size_t maxThreads = std::min<size_t>(hw, 16);
    const size_t threads = std::min(maxThreads, count);
    if (threads <= 1) {
        for (size_t i = 0; i < count; ++i) fn(i);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(threads - 1);
    const size_t chunk = (count + threads - 1) / threads;
    for (size_t t = 1; t < threads; ++t) {
        const size_t begin = t * chunk;
        const size_t end = std::min(count, begin + chunk);
        if (begin >= end) break;
        pool.emplace_back([begin, end, &fn] {
            for (size_t i = begin; i < end; ++i) fn(i);
        });
    }
    const size_t headEnd = std::min(count, chunk);
    for (size_t i = 0; i < headEnd; ++i) fn(i);
    for (auto& th : pool) th.join();
}

// ------------------------------------------------------- 各通道数据读取

// ZIP 解压一个通道
bool InflateChannel(const uint8_t* src, size_t srcSize, uint8_t* dst, size_t dstSize,
                    size_t& consumed) {
    mz_stream stream{};
    std::memset(&stream, 0, sizeof(stream));
    if (mz_inflateInit(&stream) != MZ_OK) return false;

    stream.next_in = const_cast<unsigned char*>(src);
    stream.avail_in = static_cast<unsigned int>(srcSize);
    stream.next_out = dst;
    stream.avail_out = static_cast<unsigned int>(dstSize);

    int status = mz_inflate(&stream, MZ_FINISH);
    consumed = static_cast<size_t>(stream.total_in);
    const size_t produced = static_cast<size_t>(stream.total_out);
    mz_inflateEnd(&stream);

    return (status == MZ_OK || status == MZ_STREAM_END) && produced == dstSize;
}

// ZIP + 预测：逐行差分还原
void UndoPrediction(uint8_t* data, uint32_t width, uint32_t height, uint16_t depth) {
    const size_t bps = BytesPerSample(depth);
    const size_t rowBytes = static_cast<size_t>(width) * bps;
    for (uint32_t y = 0; y < height; ++y) {
        uint8_t* row = data + static_cast<size_t>(y) * rowBytes;
        for (size_t x = bps; x < rowBytes; ++x) {
            row[x] = static_cast<uint8_t>(row[x] + row[x - bps]);
        }
    }
}

struct CompositePlan {
    bool ok = false;
    std::string error;
    uint32_t colorChannels = 0;
    uint32_t alphaChannels = 0;
    uint16_t compression = 0xFFFF;
};

CompositePlan PlanFor(const PsdInfo& info) {
    CompositePlan plan;
    plan.compression = info.compositeCompression;

    // 防御：channels==0 会让空通道容器一路走到 sampleCh(0,...) 的越界访问
    if (info.channels == 0) {
        plan.error = "channel count is zero";
        return plan;
    }

    switch (info.colorMode) {
        case ColorMode::Bitmap:
        case ColorMode::Grayscale:
        case ColorMode::Duotone:
        case ColorMode::Indexed:
            plan.colorChannels = 1;
            break;
        case ColorMode::RGB:
        case ColorMode::Lab:
            plan.colorChannels = 3;
            break;
        case ColorMode::CMYK:
            plan.colorChannels = 4;
            break;
        case ColorMode::Multichannel:
            plan.colorChannels = std::min<uint32_t>(info.channels, 4);
            break;
        default:
            plan.error = "unsupported color mode";
            return plan;
    }

    if (info.channels < plan.colorChannels) {
        plan.error = "channel count smaller than color mode requires";
        return plan;
    }
    plan.alphaChannels = info.channels - plan.colorChannels;
    plan.ok = true;
    return plan;
}

// Bitmap（黑白 1-bit）合并图：每字节 8 像素、高位在前，0 = 黑、1 = 白。
// 与常规通道管线彻底分离 —— 常规管线按 BytesPerSample(1) = depth/8 = 0 分配，
// 必然得到空通道缓冲并在 32 位分支解引用空指针（任何黑白 PSD 都崩）。
CompositeResult DecodeBitmap1bpp(const uint8_t* data, size_t size, const PsdInfo& info,
                                 const CompositeOptions& options) {
    const auto t0 = std::chrono::steady_clock::now();
    CompositeResult result;

    const uint32_t width = info.width;
    const uint32_t height = info.height;
    const size_t bitRowBytes = (static_cast<size_t>(width) + 7) / 8;
    const size_t channelBytes = bitRowBytes * height;
    if (bitRowBytes == 0 || channelBytes == 0) {
        result.error = "invalid bitmap size";
        return result;
    }
    if (info.compositeOffset == 0 || size < 2 ||
        info.compositeOffset > size - 2) {
        result.error = "no merged image data (file may be saved without maximize compatibility)";
        return result;
    }

    Cursor cur(data + info.compositeOffset, size - info.compositeOffset);
    uint16_t compression = 0;
    if (!cur.u16(compression)) {
        result.error = "compression word missing";
        return result;
    }
    result.compression = compression;

    std::vector<uint8_t> bits(channelBytes, 0);
    if (compression == 0) {
        // ---- Raw：位平面直接连续存放 ----
        if (cur.remaining() < channelBytes) {
            result.error = "raw image data truncated";
            return result;
        }
        std::memcpy(bits.data(), cur.ptr(), channelBytes);
    } else if (compression == 1) {
        // ---- RLE：行长度表 PSD 2 字节/项、PSB 4 字节/项（与常规管线同规则） ----
        const size_t entries = static_cast<size_t>(height);
        std::vector<uint32_t> lens(entries, 0);
        std::vector<uint32_t> offs(entries, 0);
        if (info.isPsb) {
            if (cur.remaining() < entries * 4) {
                result.error = "rle table truncated";
                return result;
            }
            const uint8_t* table = cur.ptr();
            for (size_t i = 0; i < entries; ++i) {
                lens[i] = (static_cast<uint32_t>(table[i * 4]) << 24) |
                          (static_cast<uint32_t>(table[i * 4 + 1]) << 16) |
                          (static_cast<uint32_t>(table[i * 4 + 2]) << 8) |
                          static_cast<uint32_t>(table[i * 4 + 3]);
            }
            cur.skip(entries * 4);
        } else {
            if (cur.remaining() < entries * 2) {
                result.error = "rle table truncated";
                return result;
            }
            const uint8_t* table = cur.ptr();
            for (size_t i = 0; i < entries; ++i) {
                lens[i] = static_cast<uint32_t>((table[i * 2] << 8) | table[i * 2 + 1]);
            }
            cur.skip(entries * 2);
        }
        const uint8_t* payload = cur.ptr();
        const size_t payloadSize = cur.remaining();
        uint64_t running = 0;
        for (size_t i = 0; i < entries; ++i) {
            offs[i] = static_cast<uint32_t>(running);
            running += lens[i];
        }
        if (running > payloadSize) {
            result.error = "rle payload truncated";
            return result;
        }
        for (uint32_t y = 0; y < height; ++y) {
            if (!RleRow(payload + offs[y], lens[y],
                        bits.data() + static_cast<size_t>(y) * bitRowBytes, bitRowBytes)) {
                result.error = "rle row decode failed";
                return result;
            }
        }
    } else {
        // 1-bit 模式 Photoshop 只产 Raw/RLE；ZIP+预测按 bps==0 也无法还原
        result.error = "unknown compression method";
        return result;
    }

    const uint32_t step = options.decodeStep < 1 ? 1 : options.decodeStep;
    const uint32_t outW = (width + step - 1) / step;
    const uint32_t outH = (height + step - 1) / step;
    const size_t outPixels = static_cast<size_t>(outW) * outH;
    if (outPixels > CompositeResult::kMaxPixels) {
        result.error = "output too large";
        return result;
    }
    result.image.width = outW;
    result.image.height = outH;
    result.image.rgba.assign(outPixels * 4, 255);

    // 1-bit → 灰度字节（0 = 黑、255 = 白），复用 Gray8 的 sRGB/ICC 转换管线
    std::vector<uint8_t> gray(outPixels, 0);
    ParallelFor(outH, [&](size_t oy) {
        for (uint32_t ox = 0; ox < outW; ++ox) {
            const size_t sx = static_cast<size_t>(ox) * step;
            const size_t sy = static_cast<size_t>(oy) * step;
            const uint8_t b = bits[sy * bitRowBytes + (sx >> 3)];
            const int bit = (b >> (7 - (sx & 7))) & 1;
            gray[static_cast<size_t>(oy) * outW + ox] = bit ? 255 : 0;
        }
    });
    std::vector<uint8_t> rgba;
    if (!ConvertToSrgb(gray.data(), outW, outH, SrcFormat::Gray8,
                       info.iccProfile.empty() ? nullptr : info.iccProfile.data(),
                       info.iccProfile.size(), rgba)) {
        result.error = "color conversion failed";
        return result;
    }
    result.image.rgba = std::move(rgba);
    result.usedIcc = !info.iccProfile.empty();

    result.ok = true;
    const auto t1 = std::chrono::steady_clock::now();
    result.decodeMs = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
    return result;
}

// 解码主体
CompositeResult DecodeFromBuffer(const uint8_t* data, size_t size, const PsdInfo& info,
                                 const CompositeOptions& options) {
    const auto t0 = std::chrono::steady_clock::now();
    CompositeResult result;

    if (!info.ok) {
        result.error = "psd header not parsed";
        return result;
    }
    // 无回绕写法：等价于 compositeOffset + 2 <= size，不可信的 u64 偏移无法靠加法回绕绕过
    if (info.compositeOffset == 0 || size < 2 || info.compositeOffset > size - 2) {
        result.error = "no merged image data (file may be saved without maximize compatibility)";
        return result;
    }
    if (static_cast<uint64_t>(info.width) * info.height > CompositeResult::kMaxPixels) {
        result.error = "image too large";
        return result;
    }

    // Bitmap（黑白 1-bit）：常规管线对 depth==1 必然产生空通道缓冲，走独立路径
    if (info.depth == 1) {
        return DecodeBitmap1bpp(data, size, info, options);
    }

    const CompositePlan plan = PlanFor(info);
    if (!plan.ok) {
        result.error = plan.error;
        return result;
    }
    result.compression = plan.compression;

    Cursor cur(data + info.compositeOffset, size - info.compositeOffset);
    uint16_t compression = 0;
    if (!cur.u16(compression)) {
        result.error = "compression word missing";
        return result;
    }

    const uint32_t width = info.width;
    const uint32_t height = info.height;
    const uint16_t depth = info.depth;
    const size_t bps = BytesPerSample(depth);
    const size_t rowBytes = static_cast<size_t>(width) * bps;
    const size_t channelBytes = rowBytes * height;
    const uint32_t channels = plan.colorChannels + plan.alphaChannels;

    // 记录每行在文件中的偏移（RLE 与 Raw 共用）
    struct RowLoc {
        uint32_t offset;
        uint32_t length;
    };
    std::vector<RowLoc> rows(static_cast<size_t>(channels) * height);

    // 每个通道解出来的原始字节
    std::vector<std::vector<uint8_t>> channelData;
    const bool needAllChannels = true;
    (void)needAllChannels;

    // 只取需要的通道：颜色 + 第一个 alpha
    std::vector<uint32_t> wantedChannels;
    for (uint32_t c = 0; c < plan.colorChannels; ++c) wantedChannels.push_back(c);
    if (plan.alphaChannels > 0) wantedChannels.push_back(plan.colorChannels);

    if (compression == 0) {
        // ---- Raw：逐行是连续的，直接切片 ----
        const uint8_t* base = cur.ptr();
        const size_t need = channelBytes * channels;
        if (cur.remaining() < need) {
            result.error = "raw image data truncated";
            return result;
        }
        for (uint32_t c = 0; c < channels; ++c) {
            for (uint32_t y = 0; y < height; ++y) {
                rows[static_cast<size_t>(c) * height + y] = {
                    static_cast<uint32_t>(c * channelBytes + static_cast<size_t>(y) * rowBytes),
                    static_cast<uint32_t>(rowBytes)};
            }
        }
        channelData.resize(wantedChannels.size());
        for (size_t w = 0; w < wantedChannels.size(); ++w) {
            const uint32_t c = wantedChannels[w];
            channelData[w].assign(base + c * channelBytes, base + (c + 1) * channelBytes);
        }
    } else if (compression == 1) {
        // ---- RLE ----
        // 行长度表：先通道、后行。PSD 是 2 字节/项，PSB 是 4 字节/项。
        const size_t countEntries = static_cast<size_t>(channels) * height;
        if (info.isPsb) {
            if (cur.remaining() < countEntries * 4) {
                result.error = "rle table truncated";
                return result;
            }
            const uint8_t* table = cur.ptr();
            for (size_t i = 0; i < countEntries; ++i) {
                rows[i].length = (static_cast<uint32_t>(table[i * 4]) << 24) |
                                 (static_cast<uint32_t>(table[i * 4 + 1]) << 16) |
                                 (static_cast<uint32_t>(table[i * 4 + 2]) << 8) |
                                 static_cast<uint32_t>(table[i * 4 + 3]);
            }
            cur.skip(countEntries * 4);
        } else {
            if (cur.remaining() < countEntries * 2) {
                result.error = "rle table truncated";
                return result;
            }
            const uint8_t* table = cur.ptr();
            for (size_t i = 0; i < countEntries; ++i) {
                rows[i].length =
                    static_cast<uint32_t>((table[i * 2] << 8) | table[i * 2 + 1]);
            }
            cur.skip(countEntries * 2);
        }

        // 累加得到每行起始偏移
        const uint8_t* payload = cur.ptr();
        const size_t payloadSize = cur.remaining();
        uint64_t running = 0;
        for (size_t i = 0; i < countEntries; ++i) {
            rows[i].offset = static_cast<uint32_t>(running);
            running += rows[i].length;
        }
        if (running > payloadSize) {
            result.error = "rle payload truncated";
            return result;
        }

        channelData.resize(wantedChannels.size());
        for (size_t w = 0; w < wantedChannels.size(); ++w) {
            channelData[w].assign(channelBytes, 0);
        }

        // 行与行互不依赖，按行并行
        const size_t jobCount = static_cast<size_t>(wantedChannels.size()) * height;
        std::vector<uint8_t> failed(jobCount, 0);
        ParallelFor(jobCount, [&](size_t job) {
            const size_t w = job / height;
            const size_t y = job % height;
            const uint32_t c = wantedChannels[w];
            const RowLoc& loc = rows[static_cast<size_t>(c) * height + y];
            uint8_t* dst = channelData[w].data() + y * rowBytes;
            if (!RleRow(payload + loc.offset, loc.length, dst, rowBytes)) failed[job] = 1;
        });
        for (uint8_t f : failed) {
            if (f) {
                result.error = "rle row decode failed";
                return result;
            }
        }
    } else if (compression == 2 || compression == 3) {
        // ---- ZIP ----（逐通道 zlib 流，边界靠解压消耗量推进）
        channelData.resize(wantedChannels.size());
        const uint8_t* p = cur.ptr();
        size_t left = cur.remaining();
        uint32_t nextChannel = 0;
        // 通道按 0..channels-1 顺序排列，需要全部解（即使不需要也得跳过）
        for (uint32_t c = 0; c < channels; ++c) {
            std::vector<uint8_t> buf(channelBytes);
            size_t consumed = 0;
            if (!InflateChannel(p, left, buf.data(), channelBytes, consumed)) {
                result.error = "zip channel inflate failed";
                return result;
            }
            p += consumed;
            left -= consumed;
            if (compression == 3) UndoPrediction(buf.data(), width, height, depth);
            // 找它在 wantedChannels 里的位置
            for (size_t w = 0; w < wantedChannels.size(); ++w) {
                if (wantedChannels[w] == c) {
                    channelData[w] = std::move(buf);
                    break;
                }
            }
            ++nextChannel;
        }
        (void)nextChannel;
    } else {
        result.error = "unknown compression method";
        return result;
    }

    // ------------------------------------------------ 组装成 8 位 RGBA
    const size_t pixelCount = static_cast<size_t>(width) * height;
    const bool hasAlphaChannel = plan.alphaChannels > 0;
    const bool fast8 = (depth == 8);

    // 8 位（绝大多数文件）直接用原始字节，不再分配 3 份 uint16 中间缓冲：
    // 一个 155 兆像素的文件原本要额外吃掉约 932MB。
    std::vector<uint16_t> s0, s1, s2, s3;
    std::vector<uint16_t> alpha16;
    auto wide = [&](size_t idx) -> std::vector<uint16_t>& {
        switch (idx) {
            case 0: return s0;
            case 1: return s1;
            case 2: return s2;
            default: return s3;
        }
    };
    if (!fast8) {
        for (size_t w = 0; w < plan.colorChannels; ++w) {
            ToSamples16(channelData[w].data(), pixelCount, depth, wide(w));
        }
        if (hasAlphaChannel) {
            ToSamples16(channelData[plan.colorChannels].data(), pixelCount, depth, alpha16);
        }
    }

    const uint32_t step = options.decodeStep < 1 ? 1 : options.decodeStep;
    const uint32_t outW = (width + step - 1) / step;
    const uint32_t outH = (height + step - 1) / step;
    const size_t outPixels = static_cast<size_t>(outW) * outH;
    if (outPixels > CompositeResult::kMaxPixels) {
        result.error = "output too large";
        return result;
    }

    auto sampleCh = [&](size_t ch, uint32_t ox, uint32_t oy) -> uint8_t {
        const size_t i = static_cast<size_t>(oy) * step * width + static_cast<size_t>(ox) * step;
        if (fast8) return channelData[ch][i];
        return static_cast<uint8_t>(wide(ch)[i] >> 8);
    };
    auto sampleAlpha = [&](uint32_t ox, uint32_t oy) -> uint8_t {
        if (!hasAlphaChannel) return 255;
        const size_t i = static_cast<size_t>(oy) * step * width + static_cast<size_t>(ox) * step;
        if (fast8) return channelData[plan.colorChannels][i];
        return static_cast<uint8_t>(alpha16[i] >> 8);
    };

    result.image.width = outW;
    result.image.height = outH;
    result.image.rgba.assign(outPixels * 4, 255);

    const bool hasPalette = !info.paletteRgb.empty();

    // 先按模式生成 outW×outH 的 8 位源像素缓冲，再统一转 sRGB。
    // 放在输出分辨率上做，降采样时省内存。
    std::vector<uint8_t> srcBytes;
    SrcFormat srcFormat = SrcFormat::Rgb24;
    bool needColorConvert = true;

    switch (info.colorMode) {
        case ColorMode::RGB:
            srcFormat = SrcFormat::Rgb24;
            break;
        case ColorMode::CMYK:
            srcFormat = SrcFormat::Cmyk32;
            break;
        case ColorMode::Grayscale:
        case ColorMode::Duotone:
            srcFormat = SrcFormat::Gray8;
            break;
        default:
            needColorConvert = false;
            break;
    }

    if (needColorConvert) {
        const int comps = (srcFormat == SrcFormat::Cmyk32) ? 4
                          : (srcFormat == SrcFormat::Gray8) ? 1
                                                            : 3;
        srcBytes.resize(outPixels * comps);
        ParallelFor(outH, [&](size_t oy) {
            for (uint32_t ox = 0; ox < outW; ++ox) {
                const size_t o = oy * outW + ox;
                for (int c = 0; c < comps; ++c) {
                    srcBytes[o * comps + c] = sampleCh(static_cast<size_t>(c), ox,
                                                       static_cast<uint32_t>(oy));
                }
            }
        });
        std::vector<uint8_t> rgba;
        if (!ConvertToSrgb(srcBytes.data(), outW, outH, srcFormat,
                           info.iccProfile.empty() ? nullptr : info.iccProfile.data(),
                           info.iccProfile.size(), rgba)) {
            result.error = "color conversion failed";
            return result;
        }
        result.image.rgba = std::move(rgba);
        result.usedIcc = !info.iccProfile.empty();
    } else {
        switch (info.colorMode) {
            case ColorMode::Indexed: {
                if (!hasPalette) {
                    result.error = "indexed image without palette";
                    return result;
                }
                ParallelFor(outH, [&](size_t oy) {
                    for (uint32_t ox = 0; ox < outW; ++ox) {
                        const size_t o = oy * outW + ox;
                        const uint8_t idx = sampleCh(0, ox, static_cast<uint32_t>(oy));
                        const uint8_t* p = info.paletteRgb.data() + static_cast<size_t>(idx) * 3;
                        result.image.rgba[o * 4 + 0] = p[0];
                        result.image.rgba[o * 4 + 1] = p[1];
                        result.image.rgba[o * 4 + 2] = p[2];
                    }
                });
                break;
            }
            case ColorMode::Lab: {
                ParallelFor(outH, [&](size_t oy) {
                    for (uint32_t ox = 0; ox < outW; ++ox) {
                        const size_t o = oy * outW + ox;
                        const uint32_t y = static_cast<uint32_t>(oy);
                        const double L = sampleCh(0, ox, y) / 255.0 * 100.0;
                        const double a = sampleCh(1, ox, y) / 255.0 * 255.0 - 128.0;
                        const double b = sampleCh(2, ox, y) / 255.0 * 255.0 - 128.0;
                        const double fy = (L + 16.0) / 116.0;
                        const double fx = fy + a / 500.0;
                        const double fz = fy - b / 200.0;
                        auto finv = [](double t) {
                            const double t3 = t * t * t;
                            return (t3 > 0.008856) ? t3 : (t - 16.0 / 116.0) / 7.787;
                        };
                        const double X = 0.9642 * finv(fx);
                        const double Y = 1.0 * finv(fy);
                        const double Z = 0.8249 * finv(fz);
                        const double Xd = X * 0.9555766 - Y * 0.0230393 + Z * 0.0631636;
                        const double Yd = -X * 0.0282895 + Y * 1.0099416 + Z * 0.0210077;
                        const double Zd = X * 0.0122982 - Y * 0.0204830 + Z * 1.3299098;
                        const double rl = 3.2404542 * Xd - 1.5371385 * Yd - 0.4985314 * Zd;
                        const double gl = -0.9692660 * Xd + 1.8760108 * Yd + 0.0415560 * Zd;
                        const double bll = 0.0556434 * Xd - 0.2040259 * Yd + 1.0572252 * Zd;
                        auto gamma = [](double v) {
                            if (v <= 0.0031308) return 12.92 * v;
                            return 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
                        };
                        auto c8 = [](double v) -> uint8_t {
                            if (v <= 0.0) return 0;
                            if (v >= 1.0) return 255;
                            return static_cast<uint8_t>(v * 255.0 + 0.5);
                        };
                        result.image.rgba[o * 4 + 0] = c8(gamma(rl));
                        result.image.rgba[o * 4 + 1] = c8(gamma(gl));
                        result.image.rgba[o * 4 + 2] = c8(gamma(bll));
                    }
                });
                break;
            }
            case ColorMode::Multichannel: {
                const size_t nc = plan.colorChannels;
                ParallelFor(outH, [&](size_t oy) {
                    for (uint32_t ox = 0; ox < outW; ++ox) {
                        const size_t o = oy * outW + ox;
                        const uint32_t y = static_cast<uint32_t>(oy);
                        const uint8_t r = sampleCh(0, ox, y);
                        const uint8_t g = (nc >= 2) ? sampleCh(1, ox, y) : r;
                        const uint8_t b = (nc >= 3) ? sampleCh(2, ox, y) : r;
                        result.image.rgba[o * 4 + 0] = r;
                        result.image.rgba[o * 4 + 1] = g;
                        result.image.rgba[o * 4 + 2] = b;
                    }
                });
                break;
            }
            case ColorMode::Bitmap:
                result.error = "bitmap (1-bit) mode not yet supported";
                return result;
            default:
                result.error = "unsupported color mode";
                return result;
        }
    }

    // ------------------------------------------------ alpha
    if (hasAlphaChannel) {
        bool anyTransparent = false;
        for (size_t oy = 0; oy < outH && !anyTransparent; ++oy) {
            for (uint32_t ox = 0; ox < outW; ++ox) {
                if (sampleAlpha(ox, static_cast<uint32_t>(oy)) != 255) {
                    anyTransparent = true;
                    break;
                }
            }
        }
        // layerCount < 0 时首 alpha 明确是透明信息；否则只在真存在透明像素时才采用
        if (info.layerCount < 0 || anyTransparent) {
            ParallelFor(outH, [&](size_t oy) {
                for (uint32_t ox = 0; ox < outW; ++ox) {
                    const size_t o = oy * outW + ox;
                    result.image.rgba[o * 4 + 3] = sampleAlpha(ox, static_cast<uint32_t>(oy));
                }
            });
            result.hasAlpha = anyTransparent || info.layerCount < 0;
        }
    }

    result.ok = true;
    const auto t1 = std::chrono::steady_clock::now();
    result.decodeMs = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());
    return result;
}

}  // namespace

CompositeResult DecodeCompositeFromMemory(const uint8_t* data, size_t size, const PsdInfo& info,
                                          const CompositeOptions& options) {
    try {
        return DecodeFromBuffer(data, size, info, options);
    } catch (const std::bad_alloc&) {
        CompositeResult r;
        r.error = "out of memory";
        return r;
    } catch (...) {
        CompositeResult r;
        r.error = "unexpected decode failure";
        return r;
    }
}

CompositeResult DecodeComposite(const std::wstring& path, const PsdInfo& info,
                                const CompositeOptions& options) {
    CompositeResult fail;

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        fail.error = "cannot open file";
        return fail;
    }

    LARGE_INTEGER sizeLi{};
    if (!GetFileSizeEx(file, &sizeLi)) {
        CloseHandle(file);
        fail.error = "cannot stat file";
        return fail;
    }
    const uint64_t fileSize = static_cast<uint64_t>(sizeLi.QuadPart);
    if (fileSize == 0) {
        CloseHandle(file);
        fail.error = "empty file";
        return fail;
    }

    // x64 下映射是虚拟地址，按页换入，1GB 文件也没问题
    HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!mapping) {
        CloseHandle(file);
        fail.error = "cannot map file";
        return fail;
    }
    const void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    if (!view) {
        CloseHandle(mapping);
        CloseHandle(file);
        fail.error = "cannot map view";
        return fail;
    }

    CompositeResult result = DecodeCompositeFromMemory(static_cast<const uint8_t*>(view),
                                                       static_cast<size_t>(fileSize), info, options);

    UnmapViewOfFile(view);
    CloseHandle(mapping);
    CloseHandle(file);
    return result;
}

void SetCompositeParallel(bool enabled) {
    g_compositeParallel.store(enabled, std::memory_order_relaxed);
}

}  // namespace v233
