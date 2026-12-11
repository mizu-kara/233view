// pdf_probe.cpp — 命令行验证 PDF/AI 渲染
#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <string>
#include <vector>

#include "v233/image_wic.h"
#include "v233/pdf.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::printf("usage: pdf_probe <file.pdf|file.ai> <out.png> [targetLongest]\n");
        return 1;
    }
    const unsigned target = (argc > 3) ? static_cast<unsigned>(_wtoi(argv[3])) : 400u;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::string err;
    if (!v233::PdfInitialize(&err)) {
        std::printf("pdfium init FAILED: %s\n", err.c_str());
        CoUninitialize();
        return 2;
    }
    std::printf("pdfium        : loaded\n");

    v233::PdfPageInfo info;
    if (v233::PdfGetInfo(argv[1], info, &err)) {
        std::printf("pages         : %d\n", info.pageCount);
        std::printf("page0 size    : %.1f x %.1f pt\n", info.widthPt, info.heightPt);
    } else {
        std::printf("info FAILED   : %s\n", err.c_str());
    }

    auto r = v233::PdfRenderPage(argv[1], 0, target);

    // --all：把所有页（AI 多画板）拼成一张
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--all") == 0) {
            r = v233::PdfRenderAllPages(argv[1], target, 24);
            break;
        }
    }
    if (!r.ok) {
        std::printf("render FAILED : %s\n", r.error.c_str());
        CoUninitialize();
        return 3;
    }
    std::printf("rendered      : %u x %u BGRA\n", r.width, r.height);

    std::vector<uint8_t> rgba(static_cast<size_t>(r.width) * r.height * 4);
    for (size_t i = 0; i < static_cast<size_t>(r.width) * r.height; ++i) {
        rgba[i * 4 + 0] = r.bgra[i * 4 + 2];
        rgba[i * 4 + 1] = r.bgra[i * 4 + 1];
        rgba[i * 4 + 2] = r.bgra[i * 4 + 0];
        rgba[i * 4 + 3] = 255;
    }
    const bool saved = v233::SavePng(rgba.data(), r.width, r.height, argv[2]);
    std::printf("saved         : %s\n", saved ? "OK" : "FAILED");

    CoUninitialize();
    return saved ? 0 : 4;
}
