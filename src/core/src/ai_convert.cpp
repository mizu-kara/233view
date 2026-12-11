// ai_convert.cpp — Illustrator 转换与缓存
#include "v233/ai_convert.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace v233 {
namespace {

// FNV-1a 64：只用来做缓存文件名，不承担安全职责
uint64_t Fnv1a(const wchar_t* s) {
    uint64_t h = 1469598103934665603ull;
    for (; s && *s; ++s) {
        const uint32_t c = static_cast<uint32_t>(*s);
        h ^= static_cast<uint64_t>(c & 0xFF);
        h *= 1099511628211ull;
        h ^= static_cast<uint64_t>((c >> 8) & 0xFF);
        h *= 1099511628211ull;
    }
    return h;
}

std::wstring CacheDirectory() {
    wchar_t base[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";

    std::wstring dir(base);
    dir += L"\\233View\\ai";
    // 逐级创建
    for (size_t i = dir.find(L'\\', base[0] ? wcslen(base) : 0); i != std::wstring::npos;
         i = dir.find(L'\\', i + 1)) {
        CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool FileExistsNonEmpty(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return false;
    return d.nFileSizeLow != 0 || d.nFileSizeHigh != 0;
}

}  // namespace

std::wstring AiCachePathFor(const std::wstring& sourcePath) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(sourcePath.c_str(), GetFileExInfoStandard, &d)) return L"";

    // 键 = 路径 + 大小 + 修改时间，任一变化都会重新转换
    wchar_t key[64]{};
    swprintf_s(key, L"%llu", static_cast<unsigned long long>(
                                 (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow));
    wchar_t mt[64]{};
    swprintf_s(mt, L"%llu", static_cast<unsigned long long>(
                                (static_cast<uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32) |
                                d.ftLastWriteTime.dwLowDateTime));

    std::wstring composite = sourcePath + L"|" + key + L"|" + mt;
    const uint64_t h = Fnv1a(composite.c_str());

    const std::wstring dir = CacheDirectory();
    if (dir.empty()) return L"";

    wchar_t name[64]{};
    swprintf_s(name, L"\\%016llx.ai", static_cast<unsigned long long>(h));
    return dir + name;
}

bool AiEnsureConverted(const std::wstring& sourcePath, const std::wstring& helperDir,
                       int timeoutMs, std::wstring& outConverted, std::string* error) {
    outConverted.clear();
    if (sourcePath.empty()) {
        if (error) *error = "empty source";
        return false;
    }

    const std::wstring cached = AiCachePathFor(sourcePath);
    if (cached.empty()) {
        if (error) *error = "cannot resolve cache path";
        return false;
    }
    if (FileExistsNonEmpty(cached)) {
        outConverted = cached;
        return true;
    }

    const std::wstring helper = helperDir + L"\\233Render.exe";
    if (GetFileAttributesW(helper.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (error) *error = "233Render.exe not found";
        return false;
    }

    // 先写临时文件，成功后再改名，避免留下半截缓存
    const std::wstring tmp = cached + L".tmp.ai";
    DeleteFileW(tmp.c_str());

    std::wstring cmd = L"\"" + helper + L"\" --ai-pdf --in \"" + sourcePath + L"\" --out \"" +
                       tmp + L"\"";
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, helperDir.c_str(), &si, &pi)) {
        if (error) *error = "cannot start helper";
        return false;
    }

    const DWORD wait = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(timeoutMs));
    if (wait != WAIT_OBJECT_0) {
        // 超时：必须先终止进程再关句柄 —— 反过来 TerminateProcess 拿到的是
        // 已失效的句柄，孤儿进程杀不掉继续占着用户的 Illustrator 文档，
        // 句柄值被复用时还会误伤无关对象。
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        DeleteFileW(tmp.c_str());
        if (error) *error = "Illustrator conversion timed out";
        return false;
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (exitCode != 0 || !FileExistsNonEmpty(tmp)) {
        DeleteFileW(tmp.c_str());
        if (error) *error = "Illustrator conversion failed";
        return false;
    }

    // 覆盖旧缓存
    DeleteFileW(cached.c_str());
    if (!MoveFileW(tmp.c_str(), cached.c_str())) {
        DeleteFileW(tmp.c_str());
        if (error) *error = "cannot store cache";
        return false;
    }

    outConverted = cached;
    return true;
}

std::wstring AiBoundsCachePathFor(const std::wstring& sourcePath) {
    const std::wstring ai = AiCachePathFor(sourcePath);
    if (ai.empty()) return L"";
    // 把 .ai 换成 .bounds
    const size_t dot = ai.find_last_of(L'.');
    if (dot == std::wstring::npos) return ai + L".bounds";
    return ai.substr(0, dot) + L".bounds";
}

bool AiReadCachedOverflow(const std::wstring& sourcePath, double& overflowPt,
                          double& artboardLongestPt) {
    overflowPt = 0.0;
    artboardLongestPt = 0.0;

    const std::wstring path = AiBoundsCachePathFor(sourcePath);
    if (path.empty()) return false;

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;

    char buf[4096]{};
    const size_t got = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    if (got == 0) return false;

    // 格式（helper 写）：
    //   artboards=N
    //   a=left,top,right,bottom
    //   union=left,top,right,bottom
    //   visible=...
    //   overflow=<点>
    bool have = false;
    double l = 0, t = 0, r = 0, b = 0;
    std::string text(buf, got);
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t eol = text.find('\n', pos);
        const std::string line =
            text.substr(pos, (eol == std::string::npos) ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? text.size() : eol + 1;

        if (line.rfind("overflow=", 0) == 0) {
            overflowPt = atof(line.c_str() + 9);
            have = true;
        } else if (line.rfind("union=", 0) == 0) {
            if (sscanf_s(line.c_str() + 6, "%lf,%lf,%lf,%lf", &l, &t, &r, &b) == 4) {
                artboardLongestPt = (std::max)(r - l, t - b);
            }
        }
    }
    return have;
}

}  // namespace v233
