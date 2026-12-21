#include "../src/thumb/package_logo_match.h"

#include <string>
#include <cstdio>
#include <vector>

static int Check(bool condition, const char* label) {
    if (condition) return 0;
    std::fprintf(stderr, "FAIL: %s\n", label);
    return 1;
}

int main() {
    // A tiny byte fixture is enough here: the test covers classification, while
    // DecodeToBgra and the shell integration are exercised by the project build.
    const std::vector<uint8_t> logo = {0x89, 'P', 'N', 'G', 1, 2, 3, 4};
    std::vector<uint8_t> ordinary = logo;
    ordinary[7] ^= 1;
    UCHAR digest[32]{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                   const_cast<PUCHAR>(logo.data()), static_cast<ULONG>(logo.size()),
                   digest, sizeof digest) < 0) return 2;
    constexpr char hex[] = "0123456789ABCDEF";
    char hash[65]{};
    for (size_t i = 0; i < sizeof digest; ++i) {
        hash[2 * i] = hex[digest[i] >> 4];
        hash[2 * i + 1] = hex[digest[i] & 15];
    }
    const std::string index(hash);
    if (Check(!v233::thumb::ShouldDrawBadge("PNG", logo, index), "exact package icon exempt")) return 1;
    if (Check(v233::thumb::ShouldDrawBadge("PNG", ordinary, index), "near-match PNG still badged")) return 1;
    if (Check(v233::thumb::ShouldDrawBadge("SVG", logo, index), "non-PNG always labeled")) return 1;
    if (Check(v233::thumb::ShouldDrawBadge("PNG", logo, ""), "missing index does not exempt")) return 1;
    std::vector<uint8_t> oversized((1u << 20) + 1, 0x41);
    if (Check(!v233::thumb::MatchesPackageLogo(oversized, index), "oversized stream is not exempt")) return 1;
    if (Check(!v233::thumb::MatchesPackageLogo(logo, index + "0"), "hash substring is not accepted")) return 1;
    std::puts("PASS: exact logo exempt; ordinary PNG and SVG labeled");
    return 0;
}
