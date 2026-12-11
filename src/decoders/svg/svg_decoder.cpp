// svg_decoder.cpp — SVG 解码器插件
//
// Qt 不能进 dllhost，所以 SVG 光栅化交给外部进程 233Render.exe。
// 插件通过 req->app_dir 找到它（与宿主同目录）。
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "v233_decoder.h"

#include "v233/image_wic.h"

namespace {

constexpr int kHelperTimeoutMs = 4000;

void SetError(v233_result* out, const char* msg) {
    if (out) std::snprintf(out->error, sizeof(out->error), "%s", msg ? msg : "");
}

void CopyString(char* dst, size_t cap, const char* src) {
    if (dst && cap) std::snprintf(dst, cap, "%s", src ? src : "");
}

bool ReadAll(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 || size.QuadPart > (64ll << 20)) {
        CloseHandle(f);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    DWORD got = 0;
    const BOOL ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(f);
    return ok && got == out.size();
}

bool WriteAll(const std::wstring& path, const uint8_t* data, size_t n) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(f, data, static_cast<DWORD>(n), &written, nullptr);
    CloseHandle(f);
    return written == n;
}

int32_t Probe(const uint8_t* head, size_t n) {
    if (!head || n < 4) return 0;
    // SVG 是 XML 文本：前 4KB 里找 <svg
    const size_t limit = (n < 4096) ? n : 4096;
    for (size_t i = 0; i + 4 <= limit; ++i) {
        if (head[i] == '<' && (head[i + 1] | 0x20) == 's' && (head[i + 2] | 0x20) == 'v' &&
            (head[i + 3] | 0x20) == 'g') {
            return 90;
        }
    }
    return 0;
}

// 调 233Render.exe，PNG 通过 **stdout 管道** 取回。
// 不用临时文件：更快、无需清理，也不受"某些环境禁止子进程写盘"的影响。
bool RunHelperToBuffer(const std::wstring& helper, const std::wstring& in, uint32_t size,
                       std::vector<uint8_t>& outPng) {
    outPng.clear();

    std::wstring cmd = L"\"" + helper + L"\" --in \"" + in + L"\" --out - --size " +
                       std::to_wstring(size);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return false;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    // stderr 单独丢到 NUL 设备：与 stdout 共用管道时，Qt/驱动的一条运行期
    // 警告就会混进 PNG 字节流头部，宿主解不出 PNG，缩略图随机失败。
    HANDLE errNull = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa,
                                 OPEN_EXISTING, 0, nullptr);
    if (errNull == INVALID_HANDLE_VALUE) {
        CloseHandle(readPipe);
        CloseHandle(writePipe);
        return false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = errNull;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    const std::wstring workDir = helper.substr(0, helper.find_last_of(L"\\/"));
    const BOOL started = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, workDir.c_str(), &si, &pi);
    CloseHandle(writePipe);
    CloseHandle(errNull);  // 本进程这份可继承副本不再需要
    if (!started) {
        CloseHandle(readPipe);
        return false;
    }

    // 读管道：PeekNamedPipe 轮询 + 总超时预算。
    // 原来的"无限 ReadFile 直到子进程退出"在子进程卡死（Qt 插件故障 / SVG
    // 死循环）时会把 dllhost 的缩略图线程永久阻塞住，4 秒超时永远轮不到。
    constexpr size_t kMaxBytes = 32u << 20;
    const ULONGLONG start = GetTickCount64();
    bool overflow = false;
    bool exited = false;
    while (!overflow) {
        // 排干当前可读数据
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
            uint8_t chunk[8192];
            const DWORD toRead =
                (avail < sizeof(chunk)) ? avail : static_cast<DWORD>(sizeof(chunk));
            DWORD got = 0;
            if (!ReadFile(readPipe, chunk, toRead, &got, nullptr) || got == 0) break;
            if (outPng.size() + got > kMaxBytes) {
                overflow = true;
                break;
            }
            outPng.insert(outPng.end(), chunk, chunk + got);
        }
        if (overflow) break;
        const DWORD wait = WaitForSingleObject(pi.hProcess, 50);
        if (wait == WAIT_OBJECT_0) {
            // 进程已退出：写端已关，把管道残余排干净后 avail 归零自然结束
            for (;;) {
                DWORD avail = 0;
                if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
                uint8_t chunk[8192];
                const DWORD toRead =
                    (avail < sizeof(chunk)) ? avail : static_cast<DWORD>(sizeof(chunk));
                DWORD got = 0;
                if (!ReadFile(readPipe, chunk, toRead, &got, nullptr) || got == 0) break;
                if (outPng.size() + got > kMaxBytes) {
                    overflow = true;
                    break;
                }
                outPng.insert(outPng.end(), chunk, chunk + got);
            }
            exited = true;
            break;
        }
        if (GetTickCount64() - start >= kHelperTimeoutMs) break;  // 总超时
    }
    CloseHandle(readPipe);

    bool ok = false;
    if (exited && !overflow) {
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        ok = (code == 0 && !outPng.empty());
    } else {
        // 超时/输出超限：必须先终止进程再关句柄 —— 反过来拿到的是已失效
        // 句柄，孤儿 233Render 杀不掉，句柄值复用时还会误伤无关对象。
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ok;
}

}  // namespace

static v233_status Decode(const v233_request* req, v233_result* out) {
    if (!req || !out || !req->alloc) {
        SetError(out, "invalid request");
        return V233_ERR_INTERNAL;
    }
    out->status = V233_ERR_INTERNAL;
    out->page_count = 1;
    CopyString(out->format, sizeof(out->format), "SVG");


    const uint32_t target = req->target_longest ? req->target_longest : 512;

    // 源文件：有路径直接用，否则把头部数据落到临时文件
    std::wstring source;
    bool sourceCleanup = false;
    if (req->path) {
        source = req->path;
    } else {
        wchar_t dir[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, dir) == 0) {
            SetError(out, "no temp dir");
            return V233_ERR_IO;
        }
        source = std::wstring(dir) + L"v233-svg-src.svg";
        if (!WriteAll(source, req->head, req->head_size)) {
            SetError(out, "cannot stage svg");
            return V233_ERR_IO;
        }
        sourceCleanup = true;
    }

    // 找同目录的 233Render.exe
    std::wstring helperDir = req->app_dir ? req->app_dir : L"";
    if (helperDir.empty()) {
        helperDir = source.substr(0, source.find_last_of(L"\\/"));
    }

    const std::wstring helper = helperDir + L"\\233Render.exe";

    if (GetFileAttributesW(helper.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (sourceCleanup) DeleteFileW(source.c_str());
        SetError(out, "233Render.exe 缺失");
        return V233_ERR_UNAVAILABLE;
    }

    wchar_t tempDir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tempDir) == 0) {
        if (sourceCleanup) DeleteFileW(source.c_str());
        SetError(out, "no temp dir");
        return V233_ERR_IO;
    }

    std::vector<uint8_t> png;
    const bool ok = RunHelperToBuffer(helper, source, target, png);
    if (sourceCleanup) DeleteFileW(source.c_str());

    if (!ok || png.empty()) {
        SetError(out, "SVG 光栅化失败");
        return V233_ERR_FORMAT;
    }

    v233::Bitmap32 bmp;
    if (!v233::DecodeToBgra(png.data(), png.size(), target, 0, bmp)) {
        SetError(out, "cannot decode helper png");
        return V233_ERR_FORMAT;
    }

    auto* px = static_cast<uint8_t*>(req->alloc(nullptr, bmp.pixels.size()));
    if (!px) return V233_ERR_OOM;
    std::memcpy(px, bmp.pixels.data(), bmp.pixels.size());

    out->image.width = bmp.width;
    out->image.height = bmp.height;
    out->image.stride = bmp.width * 4;
    out->image.pixels = px;
    out->status = V233_OK;
    return V233_OK;
}

static const v233_decoder_v1 kDecoder = {
    V233_DECODER_ABI,
    sizeof(v233_decoder_v1),
    "svg",
    "SVG 矢量图",
    "svg",
    &Probe,
    &Decode,
};

extern "C" __declspec(dllexport) const v233_decoder_v1* v233_decoder_entry(void) {
    return &kDecoder;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(inst);
    return TRUE;
}
