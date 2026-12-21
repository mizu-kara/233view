// Exact content matcher for PNGs that are registered as AppX package icons.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace v233::thumb {

inline bool MatchesPackageLogo(const std::vector<uint8_t>& data,
                               std::string_view index) {
    if (data.empty() || data.size() > (1u << 20) || index.empty()) return false;
#ifdef _WIN32
    UCHAR digest[32];
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                   const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()),
                   digest, sizeof digest) < 0) return false;
    constexpr char hex[] = "0123456789ABCDEF";
    char key[64];
    for (size_t i = 0; i < sizeof digest; ++i) {
        key[2 * i] = hex[digest[i] >> 4];
        key[2 * i + 1] = hex[digest[i] & 15];
    }
    size_t pos = 0;
    while (pos < index.size()) {
        const size_t end = index.find_first_of("\r\n", pos);
        const size_t length = (end == index.npos ? index.size() : end) - pos;
        if (length == sizeof key &&
            std::memcmp(index.data() + pos, key, sizeof key) == 0) return true;
        pos = end == index.npos ? index.size() : end + 1;
    }
    return false;
#else
    (void)data;
    (void)index;
    return false;
#endif
}

inline bool ShouldDrawBadge(std::string_view label, const std::vector<uint8_t>& data,
                            std::string_view index) {
    return label != "PNG" || !MatchesPackageLogo(data, index);
}

}  // namespace v233::thumb
