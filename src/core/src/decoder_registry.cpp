// decoder_registry.cpp — 插件加载与调用
#include "v233/decoder_registry.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <mutex>
#include <cstring>
#include <string>
#include <vector>

namespace v233 {
namespace plugin {
namespace {

std::mutex g_lock;
bool g_initialized = false;
std::vector<LoadedDecoder> g_decoders;
std::vector<std::wstring> g_failures;

std::wstring Join(const std::wstring& dir, const wchar_t* name) {
    if (dir.empty()) return name;
    std::wstring s = dir;
    if (s.back() != L'\\' && s.back() != L'/') s += L'\\';
    return s + name;
}

const char* SafeStr(const char* s) { return s ? s : ""; }

// 扩展名归一：小写、去掉点
std::string NormalizeExtensions(const char* raw) {
    std::string out;
    if (!raw) return out;
    for (const char* p = raw; *p; ++p) {
        char c = *p;
        if (c == ';' || c == ' ') {
            out.push_back(';');
            continue;
        }
        if (c == '.') continue;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        out.push_back(c);
    }
    // 收敛连续分号
    std::string cleaned;
    for (char c : out) {
        if (c == ';' && (cleaned.empty() || cleaned.back() == ';')) continue;
        cleaned.push_back(c);
    }
    while (!cleaned.empty() && cleaned.back() == ';') cleaned.pop_back();
    return cleaned;
}

void LoadOne(const std::wstring& file) {
    HMODULE mod = LoadLibraryW(file.c_str());
    if (!mod) {
        g_failures.push_back(file + L"  (LoadLibrary 失败, err=" +
                             std::to_wstring(GetLastError()) + L")");
        return;
    }

    auto entry = reinterpret_cast<v233_entry_fn>(
        reinterpret_cast<void*>(GetProcAddress(mod, V233_ENTRY_EXPORT)));
    if (!entry) {
        g_failures.push_back(file + L"  (缺少导出 " V233_ENTRY_EXPORT L")");
        FreeLibrary(mod);
        return;
    }

    const v233_decoder_v1* api = entry();
    if (!api) {
        g_failures.push_back(file + L"  (entry 返回空)");
        FreeLibrary(mod);
        return;
    }
    if (api->abi_version != V233_DECODER_ABI) {
        g_failures.push_back(file + L"  (ABI 不匹配: 插件 " +
                             std::to_wstring(api->abi_version) + L", 宿主 " +
                             std::to_wstring(V233_DECODER_ABI) + L")");
        FreeLibrary(mod);
        return;
    }
    if (!api->decode || !api->probe) {
        g_failures.push_back(file + L"  (虚表缺 probe/decode)");
        FreeLibrary(mod);
        return;
    }

    LoadedDecoder ld;
    ld.api = api;
    ld.module = mod;
    ld.path = file;
    g_decoders.push_back(ld);
}

void DoInitialize(const std::wstring& dir) {
    if (dir.empty()) return;

    std::wstring pattern = Join(dir, L"*.dll");
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        LoadOne(Join(dir, fd.cFileName));
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

}  // namespace

void* HostAlloc(void* /*user*/, size_t bytes) {
    if (bytes == 0) return nullptr;
    return std::malloc(bytes);
}

void HostFree(void* /*user*/, void* p) { std::free(p); }

namespace {
int32_t ProbeSafely(const v233_decoder_v1* decoder, const uint8_t* head, size_t size) {
    int32_t score = 0;
    __try {
        score = decoder->probe(head, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        score = 0;  // 插件自己崩了，当它不认，别拖垮宿主
    }
    return score;
}
}  // namespace

void Initialize(const std::wstring& decoderDir) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_initialized) return;
    g_initialized = true;
    DoInitialize(decoderDir);
}

const std::vector<LoadedDecoder>& All() { return g_decoders; }

const std::vector<std::wstring>& Failures() { return g_failures; }

// 插件声明的扩展名列表里是否有 ext（分号分隔，小写无点）
bool ExtensionDeclared(const char* list, const char* ext) {
    if (!list || !ext || !*ext) return false;
    const size_t extLen = std::strlen(ext);
    const char* p = list;
    while (*p) {
        const char* semi = std::strchr(p, ';');
        const size_t len = semi ? size_t(semi - p) : std::strlen(p);
        if (len == extLen && _strnicmp(p, ext, len) == 0) return true;
        if (!semi) break;
        p = semi + 1;
    }
    return false;
}

// 从路径里取小写扩展名（非 ASCII 直接放弃，交给 head 嗅探）
bool LowerExtOf(const wchar_t* path, char* out, size_t outCap) {
    if (!path || !out || outCap < 2) return false;
    const wchar_t* slash = wcsrchr(path, L'\\');
    const wchar_t* forward = wcsrchr(path, L'/');
    if (!slash || (forward && forward > slash)) slash = forward;
    const wchar_t* dot = wcsrchr(path, L'.');
    if (!dot || !dot[1] || (slash && dot < slash)) return false;
    size_t k = 0;
    for (const wchar_t* c = dot + 1; *c && k + 1 < outCap; ++c) {
        if (*c > 127) return false;
        out[k++] = char(tolower(int(*c)));
    }
    out[k] = '\0';
    return k > 0;
}

namespace {
bool IsNativeBitmapExtension(const char* ext) {
    static const char* const kNative[] = {
        "png", "jpg", "jpeg", "gif", "bmp", "tif", "tiff", "webp", "ico",
        "heic", "heif", "avif", "jxr", "wdp", "dds"
    };
    for (const char* one : kNative) {
        if (_stricmp(ext, one) == 0) return true;
    }
    return false;
}

}  // namespace

const char* NativeBitmapFormat(const uint8_t* d, size_t n) {
    if (!d) return "";
    auto eq = [&](size_t off, const char* sig, size_t len) {
        return n >= off + len && std::memcmp(d + off, sig, len) == 0;
    };
    if (eq(0, "\x89PNG\r\n\x1a\n", 8)) return "PNG";
    if (eq(0, "\xFF\xD8\xFF", 3)) return "JPG";
    if (eq(0, "GIF87a", 6) || eq(0, "GIF89a", 6)) return "GIF";
    if (eq(0, "BM", 2)) return "BMP";
    if (n >= 4 && !d[0] && !d[1] && (d[2] == 1 || d[2] == 2) && !d[3]) return "ICO";
    if (eq(0, "II*\x00", 4) || eq(0, "MM\x00*", 4)) return "TIFF";
    if (eq(0, "II\xBC\x01", 4) || eq(0, "MM\x00\xBC", 4)) return "JXR";
    if (eq(0, "DDS ", 4)) return "DDS";
    if (eq(0, "RIFF", 4) && eq(8, "WEBP", 4)) return "WEBP";
    if (n >= 12 && eq(4, "ftyp", 4)) {
        auto brand = [&](const char* value) {
            return _strnicmp(reinterpret_cast<const char*>(d + 8), value, 4) == 0;
        };
        if (brand("avif") || brand("avis")) return "AVIF";
        if (brand("heic") || brand("heix") || brand("hevc") || brand("hevx") ||
            brand("mif1") || brand("msf1")) return "HEIC";
    }
    return "";
}

const v233_decoder_v1* PickFor(const uint8_t* head, size_t n) {
    return PickForPath(nullptr, head, n);
}

const v233_decoder_v1* PickForPath(const wchar_t* path, const uint8_t* head, size_t n) {
    // 已确认的位图必须终止选择，不能再由错误后缀命中插件。
    if (*NativeBitmapFormat(head, n)) return nullptr;
    char ext[16] = {};
    const bool named = LowerExtOf(path, ext, sizeof(ext));
    const v233_decoder_v1* best = nullptr;
    int32_t bestScore = 0;
    std::vector<const v233_decoder_v1*> decoders;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        decoders.reserve(g_decoders.size());
        for (const auto& d : g_decoders) {
            if (d.api && d.api->probe) decoders.push_back(d.api);
        }
    }
    for (const auto* decoder : decoders) {
        if (!head || !n) break;
        const int32_t score = ProbeSafely(decoder, head, n);
        if (score > bestScore) {
            bestScore = score;
            best = decoder;
        }
    }
    // 低分文本特征（如 OBJ 的 v 行）不能覆盖明确的图片后缀。
    if (!named || bestScore >= 50) return best;
    if (IsNativeBitmapExtension(ext)) return nullptr;
    for (const auto* decoder : decoders) {
        if (ExtensionDeclared(decoder->extensions, ext)) return decoder;
    }
    return best;
}

std::wstring AllExtensions() {
    std::wstring out;
    for (const auto& d : g_decoders) {
        const std::string exts = NormalizeExtensions(SafeStr(d.api->extensions));
        size_t pos = 0;
        while (pos < exts.size()) {
            const size_t semi = exts.find(';', pos);
            const std::string one =
                exts.substr(pos, (semi == std::string::npos) ? std::string::npos : semi - pos);
            pos = (semi == std::string::npos) ? exts.size() : semi + 1;
            if (one.empty()) continue;
            if (!out.empty()) out += L";";
            out += L".";
            out.append(one.begin(), one.end());
        }
    }
    return out;
}

v233_result Invoke(const v233_decoder_v1* decoder, const InvokeContext& ctx) {
    v233_result result{};
    result.status = V233_ERR_INTERNAL;
    if (!decoder || !decoder->decode) {
        result.status = V233_ERR_UNSUPPORTED;
        return result;
    }

    v233_request req{};
    req.path = ctx.path.empty() ? nullptr : ctx.path.c_str();
    req.head = ctx.head;
    req.head_size = ctx.headSize;
    req.file_size = ctx.fileSize;
    req.page = ctx.page;
    req.target_longest = ctx.targetLongest;
    req.app_dir = ctx.appDir.empty() ? nullptr : ctx.appDir.c_str();
    req.alloc_user = nullptr;
    req.alloc = &HostAlloc;
    req.free = &HostFree;

    __try {
        // 以函数**返回值**为准。
        // 插件可能往 out->status 里留了别的值（比如初始化时写的 INTERNAL），
        // 再在返回时给正确的状态码——只读 out->status 会丢掉 NEED_MORE 之类的信号。
        if (ctx.source && ctx.source->read_at &&
            decoder->struct_size >= offsetof(v233_decoder_v1, decode_stream) + sizeof(decoder->decode_stream) &&
            decoder->decode_stream) {
            result.status = decoder->decode_stream(&req, ctx.source, &result);
        } else {
            result.status = decoder->decode(&req, &result);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result.status = V233_ERR_INTERNAL;
        // 插件崩溃前可能已通过 HostAlloc 分配并写进 result —— 无条件置空会
        // 让 dllhost/看图器在长驻进程里反复漏块，free 后再置空。
        if (result.image.pixels) {
            std::free(result.image.pixels);
            result.image.pixels = nullptr;
        }
        result.image.width = result.image.height = result.image.stride = 0;
        const char* msg = "解码器崩溃（已隔离）";
        size_t i = 0;
        for (; msg[i] && i + 1 < sizeof(result.error); ++i) result.error[i] = msg[i];
        result.error[i] = 0;
    }

    if (result.status != V233_OK && result.image.pixels) {
        std::free(result.image.pixels);
        result.image.pixels = nullptr;
    }
    return result;
}

void Release(v233_result& result) {
    if (result.image.pixels) {
        std::free(result.image.pixels);
        result.image.pixels = nullptr;
    }
    result.image.width = result.image.height = result.image.stride = 0;
}

}  // namespace plugin
}  // namespace v233
