// psd_dump.cpp — 命令行勘察工具：验证 PSD/PSB 解析结果
#include <windows.h>

#include <objbase.h>

#include <cstdio>
#include <string>

#include "v233/image_wic.h"
#include "v233/psd.h"
#include "v233/psd_composite.h"

static const char* ModeName(v233::ColorMode m) {
    switch (m) {
        case v233::ColorMode::Bitmap: return "Bitmap";
        case v233::ColorMode::Grayscale: return "Grayscale";
        case v233::ColorMode::Indexed: return "Indexed";
        case v233::ColorMode::RGB: return "RGB";
        case v233::ColorMode::CMYK: return "CMYK";
        case v233::ColorMode::Multichannel: return "Multichannel";
        case v233::ColorMode::Duotone: return "Duotone";
        case v233::ColorMode::Lab: return "Lab";
    }
    return "?";
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);  // 无缓冲，便于定位崩溃点
    const HRESULT cohr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(cohr)) std::printf("CoInitializeEx failed: 0x%08lX\n", static_cast<unsigned long>(cohr));

    std::wstring path = (argc > 1) ? argv[1] : L"";
    if (path.empty()) {
        std::printf("usage: psd_dump <file.psd|file.psb> [--save-thumb out.jpg]\n");
        return 1;
    }

    LARGE_INTEGER t0{};
    QueryPerformanceCounter(&t0);

    v233::PsdInfo info;
    const bool ok = v233::ParsePsd(path, info);

    LARGE_INTEGER t1{};
    QueryPerformanceCounter(&t1);
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    const double ms = (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;

    if (!ok) {
        std::printf("FAILED: %s\n", info.error.empty() ? "unknown" : info.error.c_str());
        return 2;
    }

    std::printf("ok=%d  %s  %.2f ms\n", ok ? 1 : 0, info.isPsb ? "PSB" : "PSD", ms);
    std::printf("canvas   : %u x %u, %u ch, %u-bit, %s\n", info.width, info.height,
                info.channels, info.depth, ModeName(info.colorMode));
    std::printf("layers   : %d (hasLayers=%d)\n", info.layerCount, info.hasLayers ? 1 : 0);
    std::printf("dpi      : %.1f x %.1f\n", info.dpiX, info.dpiY);
    std::printf("icc      : %zu bytes\n", info.iccProfile.size());
    std::printf("thumb    : %s %ux%u fmt=%u bytes=%zu\n", info.hasThumbnail ? "yes" : "no",
                info.thumbWidth, info.thumbHeight, info.thumbFormat, info.thumbnail.size());
    std::printf("composite: offset=%llu compression=%u\n",
                static_cast<unsigned long long>(info.compositeOffset), info.compositeCompression);

    if (info.hasThumbnail && !info.thumbnail.empty()) {
        v233::Bitmap32 bmp;
        std::string err;
        LARGE_INTEGER d0{}, d1{};
        QueryPerformanceCounter(&d0);
        const bool decoded = v233::DecodeToBgra(info.thumbnail.data(), info.thumbnail.size(),
                                                 192, 0, bmp, &err);
        QueryPerformanceCounter(&d1);
        const double dms = (d1.QuadPart - d0.QuadPart) * 1000.0 / freq.QuadPart;
        if (decoded) {
            std::printf("decode   : %u x %u BGRA in %.2f ms\n", bmp.width, bmp.height, dms);
            HBITMAP hbmp = v233::CreateHBitmap(bmp);
            std::printf("hbitmap  : %p\n", static_cast<void*>(hbmp));
            if (hbmp) DeleteObject(hbmp);
        } else {
            std::printf("decode   : FAILED (%s)\n", err.c_str());
        }
    }

    if (argc > 3 && std::wstring(argv[2]) == L"--save-thumb") {
        if (!info.thumbnail.empty()) {
            FILE* f = _wfopen(argv[3], L"wb");
            if (f) {
                fwrite(info.thumbnail.data(), 1, info.thumbnail.size(), f);
                fclose(f);
                std::printf("saved    : %ls (%zu bytes)\n", argv[3], info.thumbnail.size());
            }
        }
    }

    // ---- 合并图像（全分辨率）----
    const std::wstring arg2 = (argc > 2) ? argv[2] : L"";
    if (arg2 == L"--composite" || arg2 == L"--save-composite") {
        LARGE_INTEGER c0{}, c1{};
        QueryPerformanceCounter(&c0);
        v233::CompositeResult comp = v233::DecodeComposite(path, info);
        QueryPerformanceCounter(&c1);
        const double cms = (c1.QuadPart - c0.QuadPart) * 1000.0 / freq.QuadPart;

        if (!comp.ok) {
            std::printf("composite: FAILED (%s) in %.1f ms\n", comp.error.c_str(), cms);
        } else {
            std::printf("composite: OK %u x %u RGBA in %.1f ms (internal %u ms, icc=%d, alpha=%d)\n",
                        comp.image.width, comp.image.height, cms, comp.decodeMs,
                        comp.usedIcc ? 1 : 0, comp.hasAlpha ? 1 : 0);
            if (arg2 == L"--save-composite" && argc > 3) {
                const bool saved = v233::SavePng(comp.image.rgba.data(), comp.image.width,
                                                  comp.image.height, argv[3]);
                std::printf("saved    : %ls -> %s\n", argv[3], saved ? "OK" : "FAILED");
            }
        }
    }

    CoUninitialize();
    return 0;
}
