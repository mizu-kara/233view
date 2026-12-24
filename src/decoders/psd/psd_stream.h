// Bounded PSD/PSB preview access for an Explorer stream without a file path.
#pragma once
#include "v233_decoder.h"
#include "v233/psd.h"
#include "v233/psd_composite.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace psd_stream {

inline uint32_t Big32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

// Keep only colour data, ICC and preview records for the existing PSD parser.
// Large XMP records and the actual layer payload are skipped by offset.
inline bool Metadata(const v233_request& req, const v233_source& source, v233::PsdInfo& info) {
    if (!req.head || req.head_size < 30 || !v233::LooksLikePsd(req.head, req.head_size)) return false;
    const uint64_t size = req.file_size;
    auto read = [&](uint64_t pos, uint8_t* dest, uint32_t bytes) {
        return pos <= size && bytes <= size - pos && source.read_at(source.user, pos, dest, bytes);
    };
    const uint64_t prefix = 34ull + Big32(req.head + 26);
    if (prefix > (2u << 20) || prefix > size) return false;
    std::vector<uint8_t> meta(static_cast<size_t>(prefix));
    if (!read(0, meta.data(), static_cast<uint32_t>(prefix))) return false;
    const uint32_t resources = Big32(meta.data() + prefix - 4);
    if (resources > size - prefix) return false;
    const uint64_t end = prefix + resources;
    uint64_t pos = prefix;
    for (unsigned count = 0; end - pos >= 12 && count < 4096; ++count) {
        uint8_t block[7], length[4];
        if (!read(pos, block, 7)) return false;
        if (std::memcmp(block, "8BIM", 4) && std::memcmp(block, "MeSa", 4) &&
            std::memcmp(block, "AgHg", 4) && std::memcmp(block, "PHUT", 4)) break;
        const unsigned id = (unsigned(block[4]) << 8) | block[5];
        const unsigned lenOffset = 6 + ((unsigned(block[6]) + 2) & ~1u);
        if (lenOffset + 4 > end - pos || !read(pos + lenOffset, length, 4)) break;
        const uint64_t len = Big32(length);
        const uint64_t span = lenOffset + 4 + len + (len & 1);
        if (span > end - pos) break;
        if ((id == 1033 || id == 1036 || id == 1039) && meta.size() + span <= (8u << 20)) {
            const auto old = meta.size();
            meta.resize(old + static_cast<size_t>(span));
            if (!read(pos, meta.data() + old, static_cast<uint32_t>(span))) return false;
        }
        pos += span;
    }

    // Preserve the original layer section length and signed layer count.
    // After parsing, translate the composite offset back to the real stream.
    const auto retained = static_cast<uint32_t>(meta.size() - prefix);
    for (unsigned i = 0; i < 4; ++i)
        meta[prefix - 4 + i] = static_cast<uint8_t>(retained >> (24 - 8 * i));
    const auto layerStart = meta.size();
    const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(18, size - end));
    meta.resize(layerStart + n);
    if (n && !read(end, meta.data() + layerStart, n)) return false;
    if (!v233::ParsePsdFromMemory(meta.data(), meta.size(), info)) return false;
    const uint64_t skipped = resources - retained;
    if (n < (info.isPsb ? 8u : 4u) || info.compositeOffset > size - skipped) {
        info.compositeOffset = 0;
    } else {
        info.compositeOffset += skipped;
    }
    return true;
}

inline v233::CompositeResult Composite(const v233_request& req, const v233_source& source,
                                       v233::PsdInfo& info, const v233::CompositeOptions& options) {
    // Only buffer the merged image, never hundreds of MiB of individual layers.
    const uint64_t pos = info.compositeOffset;
    if (!pos || pos >= req.file_size) return {};
    const uint64_t length = req.file_size - pos;
    if (length < 2 || length > (64u << 20)) return {};
    // The composite decoder reserves offset 0 to mean "unavailable".
    std::vector<uint8_t> tail(static_cast<size_t>(length) + 1);
    if (!source.read_at(source.user, pos, tail.data() + 1, static_cast<uint32_t>(length))) return {};
    info.compositeOffset = 1;
    info.compositeCompression = static_cast<uint16_t>((tail[1] << 8) | tail[2]);
    return v233::DecodeCompositeFromMemory(tail.data(), tail.size(), info, options);
}
}  // namespace psd_stream
