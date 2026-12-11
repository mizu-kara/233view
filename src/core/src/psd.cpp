// psd.cpp — PSD / PSB 头部、图像资源、合并图像定位
#include "v233/psd.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>

namespace v233 {
namespace {

// 大端只读游标，所有读取都做越界检查（输入不可信）
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : d_(data), n_(size), p_(0) {}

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
    bool i16(int16_t& v) {
        uint16_t t;
        if (!u16(t)) return false;
        v = static_cast<int16_t>(t);
        return true;
    }
    bool u32(uint32_t& v) {
        if (p_ + 4 > n_) return false;
        v = (static_cast<uint32_t>(d_[p_]) << 24) | (static_cast<uint32_t>(d_[p_ + 1]) << 16) |
            (static_cast<uint32_t>(d_[p_ + 2]) << 8) | static_cast<uint32_t>(d_[p_ + 3]);
        p_ += 4;
        return true;
    }
    bool u64(uint64_t& v) {
        uint32_t hi, lo;
        if (!u32(hi) || !u32(lo)) return false;
        v = (static_cast<uint64_t>(hi) << 32) | lo;
        return true;
    }
    bool skip(uint64_t n) {
        if (p_ + n > n_) return false;
        p_ += static_cast<size_t>(n);
        return true;
    }
    bool seek(uint64_t pos) {
        if (pos > n_) return false;
        p_ = static_cast<size_t>(pos);
        return true;
    }
    const uint8_t* ptr() const { return d_ + p_; }
    size_t pos() const { return p_; }
    size_t size() const { return n_; }
    size_t remaining() const { return n_ - p_; }

private:
    const uint8_t* d_;
    size_t n_;
    size_t p_;
};

constexpr uint16_t kResThumbOld = 0x0409;  // 1033, Photoshop 4
constexpr uint16_t kResThumbNew = 0x040C;  // 1036, Photoshop 5+
constexpr uint16_t kResIcc = 0x040F;       // 1039
constexpr uint16_t kResResolution = 0x03ED;
constexpr uint16_t kResVersion = 0x0421;

bool ParseHeaderAndResources(Reader& r, PsdInfo& info) {
    // ---- File Header (26 bytes) ----
    uint8_t sig[4];
    for (int i = 0; i < 4; ++i) {
        if (!r.u8(sig[i])) {
            info.error = "header truncated";
            return false;
        }
    }
    if (std::memcmp(sig, "8BPS", 4) != 0) {
        info.error = "not a PSD (missing 8BPS)";
        return false;
    }
    uint16_t version = 0;
    if (!r.u16(version)) {
        info.error = "header truncated";
        return false;
    }
    if (version != 1 && version != 2) {
        info.error = "unsupported version";
        return false;
    }
    info.isPsb = (version == 2);
    if (!r.skip(6)) {  // reserved
        info.error = "header truncated";
        return false;
    }
    if (!r.u16(info.channels) || !r.u32(info.height) || !r.u32(info.width) ||
        !r.u16(info.depth)) {
        info.error = "header truncated";
        return false;
    }
    uint16_t mode = 0;
    if (!r.u16(mode)) {
        info.error = "header truncated";
        return false;
    }
    info.colorMode = static_cast<ColorMode>(mode);

    const uint32_t maxDim = info.isPsb ? 300000u : 30000u;
    if (info.width == 0 || info.height == 0 || info.width > maxDim || info.height > maxDim) {
        char buf[80];
        std::snprintf(buf, sizeof(buf), "invalid canvas size (w=%u h=%u ch=%u dep=%u psb=%d)",
                      info.width, info.height, info.channels, info.depth,
                      info.isPsb ? 1 : 0);
        info.error = buf;
        return false;
    }
    // PSD 规范 channels 在 1..56。0 会让下游组装出空通道容器（Multichannel 分支），
    // 直接在这里拒绝。
    if (info.channels == 0 || info.channels > 56) {
        info.error = "invalid channel count";
        return false;
    }
    if (info.depth != 1 && info.depth != 8 && info.depth != 16 && info.depth != 32) {
        info.error = "invalid bit depth";
        return false;
    }

    // ---- Color Mode Data ----
    uint32_t cmLen = 0;
    if (!r.u32(cmLen)) {
        info.error = "color mode data truncated";
        return false;
    }
    if (cmLen > 0 && cmLen <= r.remaining()) {
        const uint8_t* cmData = r.ptr();
        if (info.colorMode == ColorMode::Indexed && cmLen >= 768) {
            info.paletteRgb.assign(cmData, cmData + 768);
        } else if (info.colorMode == ColorMode::Duotone) {
            info.duotoneInfo.assign(cmData, cmData + cmLen);
        }
    }
    if (!r.skip(cmLen)) {
        info.error = "color mode data truncated";
        return false;
    }

    // ---- Image Resources ----
    uint32_t irLen = 0;
    if (!r.u32(irLen)) {
        info.error = "image resources truncated";
        return false;
    }
    if (irLen > r.remaining()) {
        // 尾部被截断的文件，或只读了文件头部：只解析已存在的部分，
        // 并标记 truncated —— 此时后面的偏移都不可信。
        irLen = static_cast<uint32_t>(r.remaining());
        info.truncated = true;
    }
    const size_t irStart = r.pos();
    const size_t irEnd = irStart + irLen;
    Reader res(r.ptr(), irLen);

    while (res.remaining() >= 12) {
        uint8_t mark[4];
        for (int i = 0; i < 4; ++i) {
            if (!res.u8(mark[i])) break;
        }
        // 仅接受已知签名；未知即停止，避免误解析
        if (std::memcmp(mark, "8BIM", 4) != 0 && std::memcmp(mark, "MeSa", 4) != 0 &&
            std::memcmp(mark, "AgHg", 4) != 0 && std::memcmp(mark, "PHUT", 4) != 0) {
            break;
        }
        uint16_t id = 0;
        uint8_t nameLen = 0;
        if (!res.u16(id) || !res.u8(nameLen)) break;
        if (!res.skip(nameLen)) break;
        if ((nameLen + 1) % 2) {
            if (!res.skip(1)) break;  // Pascal 串补齐到偶数
        }
        uint32_t size = 0;
        if (!res.u32(size)) break;
        const size_t dataPos = res.pos();
        if (size > res.remaining()) break;  // 截断：放弃后续
        const uint8_t* body = res.ptr();

        switch (id) {
            case kResThumbOld:
            case kResThumbNew: {
                if (size < 28) break;
                Reader t(body, size);
                uint32_t fmt = 0, tw = 0, th = 0, widthBytes = 0, totalSize = 0, compressed = 0;
                uint16_t bits = 0, planes = 0;
                if (!t.u32(fmt) || !t.u32(tw) || !t.u32(th) || !t.u32(widthBytes) ||
                    !t.u32(totalSize) || !t.u32(compressed) || !t.u16(bits) || !t.u16(planes)) {
                    break;
                }
                const uint32_t payloadLen =
                    (fmt == 1) ? compressed : (totalSize ? totalSize : widthBytes * th);
                if (payloadLen == 0 || payloadLen > size - 28) break;
                if (tw == 0 || th == 0 || tw > 1024 || th > 1024) break;
                info.hasThumbnail = true;
                info.thumbFormat = fmt;
                info.thumbWidth = static_cast<uint16_t>(tw);
                info.thumbHeight = static_cast<uint16_t>(th);
                info.thumbnail.assign(body + 28, body + 28 + payloadLen);
                break;
            }
            case kResIcc:
                info.iccProfile.assign(body, body + size);
                break;
            case kResResolution: {
                if (size < 16) break;
                Reader q(body, size);
                uint32_t hres = 0, vres = 0;
                uint16_t unit = 0;
                if (q.u32(hres) && q.u16(unit) && q.skip(2) && q.u32(vres)) {
                    info.dpiX = static_cast<double>(hres) / 65536.0;
                    info.dpiY = static_cast<double>(vres) / 65536.0;
                    if (info.dpiX <= 1.0 || info.dpiX > 10000.0) info.dpiX = 72.0;
                    if (info.dpiY <= 1.0 || info.dpiY > 10000.0) info.dpiY = 72.0;
                }
                break;
            }
            case kResVersion: {
                if (size >= 2) {
                    uint32_t ver = (static_cast<uint32_t>(body[0]) << 24) |
                                   (static_cast<uint32_t>(body[1]) << 16);
                    info.hasLayers = (ver != 1);
                }
                break;
            }
            default:
                break;
        }

        // seek 失败说明补齐后的目标位置越过了资源区末尾 —— 游标不再前进，
        // 下一轮会重复解析同一条记录造成死循环（挂死缩略图线程/UI），必须终止。
        if (!res.seek(dataPos + size + (size % 2))) break;
    }
    r.seek(irEnd);

    // ---- Layer & Mask Info ----
    uint64_t lmLen = 0;
    if (info.isPsb) {
        if (!r.u64(lmLen)) lmLen = 0;
    } else {
        uint32_t t = 0;
        if (!r.u32(t)) t = 0;
        lmLen = t;
    }
    if (lmLen > 0 && r.remaining() >= (info.isPsb ? 8u : 4u)) {
        // 只读了文件头部时，lmLen 会超出可用数据；但 layerInfo 的开头就在此处，
        // 取两者较小的窗口即可读到 liLen 与 layerCount（用于状态栏显示层数）。
        if (lmLen > r.remaining()) info.truncated = true;
        const size_t avail = static_cast<size_t>(
            (std::min)(static_cast<uint64_t>(lmLen), static_cast<uint64_t>(r.remaining())));
        Reader lm(r.ptr(), avail);
        uint64_t liLen = 0;
        if (info.isPsb) {
            lm.u64(liLen);
        } else {
            uint32_t t = 0;
            lm.u32(t);
            liLen = t;
        }
        int16_t count = 0;
        if (lm.i16(count)) info.layerCount = count;
    }

    // ---- 合并图像位置 ----
    // 注意：只读了文件首部时，这个偏移会超出缓冲区，但它是**合法的文件偏移**，
    // 不能因为读不到就清 0 —— 否则后面无法判断"能不能解合并图"。
    // lmLen 是不可信的 u64：r.pos() + lmLen 可能回绕。回绕即非法，
    // 写入必然越界的哨兵值，让下游的无回绕判断自然拒绝。
    const uint64_t basePos = static_cast<uint64_t>(r.pos());
    if (lmLen <= (~0ull) - basePos) {
        info.compositeOffset = basePos + lmLen;
    } else {
        info.compositeOffset = ~0ull;
    }
    // 无回绕写法：等价于 compositeOffset + 2 <= r.size()。
    // 注意 r.ptr() 已含当前 pos（= compositeOffset 起点），所以这里加 lmLen 而不是 compositeOffset。
    if (r.size() >= 2 && info.compositeOffset <= static_cast<uint64_t>(r.size() - 2)) {
        Reader c(r.ptr() + static_cast<size_t>(lmLen), 2);
        uint16_t comp = 0;
        if (c.u16(comp)) info.compositeCompression = comp;
    }

    info.ok = true;
    return true;
}

}  // namespace

bool LooksLikePsd(const uint8_t* data, size_t size) {
    return size >= 26 && data && std::memcmp(data, "8BPS", 4) == 0;
}

bool ParsePsdFromMemory(const uint8_t* data, size_t size, PsdInfo& info) {
    info = PsdInfo{};
    if (!LooksLikePsd(data, size)) {
        info.error = "not a PSD";
        return false;
    }
    Reader r(data, size);
    return ParseHeaderAndResources(r, info);
}

bool ParsePsd(const std::wstring& path, PsdInfo& info) {
    info = PsdInfo{};

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        info.error = "cannot open file";
        return false;
    }

    LARGE_INTEGER sizeLi{};
    if (!GetFileSizeEx(file, &sizeLi) || sizeLi.QuadPart < 26) {
        info.error = "file too small";
        CloseHandle(file);
        return false;
    }
    const uint64_t fileSize = static_cast<uint64_t>(sizeLi.QuadPart);

    // 1GB 以上不整文件映射，改用只读首部 + 尾部探测
    const uint64_t kMapLimit = 1ull << 30;
    if (fileSize <= kMapLimit) {
        HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (map) {
            const void* view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
            if (view) {
                const bool ok = ParsePsdFromMemory(static_cast<const uint8_t*>(view),
                                                   static_cast<size_t>(fileSize), info);
                UnmapViewOfFile(view);
                CloseHandle(map);
                CloseHandle(file);
                return ok;
            }
            CloseHandle(map);
        }
    }

    // 大文件：只把前 8MB 读进内存（图像资源一定在此范围内）
    constexpr size_t kHeadBudget = 8u << 20;
    const size_t headSize = static_cast<size_t>(fileSize < kHeadBudget ? fileSize : kHeadBudget);
    std::vector<uint8_t> head(headSize);
    DWORD read = 0;
    if (!ReadFile(file, head.data(), static_cast<DWORD>(head.size()), &read, nullptr) ||
        read == 0) {
        info.error = "read failed";
        CloseHandle(file);
        return false;
    }
    head.resize(read);
    // 用 head 解析；若资源区超出预算，则视为截断（此时仍能拿到头部信息）
    const bool ok = ParsePsdFromMemory(head.data(), head.size(), info);
    if (ok) {
        // 合并图像位置按真实文件推算
        if (info.compositeOffset >= head.size()) {
            info.compositeOffset = 0;  // 需流式读取，第一版不做
        }
    }
    CloseHandle(file);
    return ok;
}

}  // namespace v233
