// scene3d_probe.cpp — 3D 渲染验证工具
//
// 用法：
//   scene3d_probe <file.fbx|glb|gltf|obj|stl> --out <png> [--size N]
//                 [--yaw deg] [--pitch deg] [--bg RRGGBBAA]
// 用途：不经过看图器就能验证「格式解析 + 光栅器」这段是否正确。
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <objbase.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "v233/image_wic.h"
#include "v233/scene3d.h"

int main(int argc, char** argv) {
    // WIC（读贴图 + 存 PNG）需要 COM 已初始化。psd_dump 的 wmain 里有，
    // 这个工具最初漏了，表现为 "save png failed"（不是写权限问题）。
    const HRESULT cohr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(cohr)) {
        std::printf("CoInitializeEx failed: 0x%08lX\n", static_cast<unsigned long>(cohr));
    }

    // Windows 的 main(char**) 拿到的是 ANSI（当前代码页，这里是 GBK），
    // 不是 UTF-8。中文路径按 UTF-8 转换会变成乱码 -> "File not found"。
    // 用 CommandLineToArgvW 直接拿宽字符参数（2026-12-13 实测踩到）。
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv || wargc < 2) {
        std::printf("usage: scene3d_probe <model> --out <png> [--size N] [--yaw deg] [--pitch deg]\n");
        if (wargv) LocalFree(wargv);
        return 2;
    }

    // 把宽参数按 UTF-8 收进 string，后续逻辑保持不变
    auto toUtf8 = [](const wchar_t* w) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? size_t(n - 1) : 0, '\0');
        if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
        return s;
    };
    std::vector<std::string> argStore;
    std::vector<char*> argPtrs;
    for (int i = 0; i < wargc; ++i) argStore.push_back(toUtf8(wargv[i]));
    LocalFree(wargv);
    for (std::string& s : argStore) argPtrs.push_back(s.data());
    argc = wargc;
    argv = argPtrs.data();


    std::string in;
    std::string outPng;
    int size = 512;
    double yawDeg = 40.0, pitchDeg = 26.0;
    double rotDeg = 0.0;
    std::string rotAxis = "x";
    bool haveBg = false;
    unsigned char bg[4] = {0, 0, 0, 0};

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            outPng = argv[++i];
        } else if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            size = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--yaw") == 0 && i + 1 < argc) {
            yawDeg = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--pitch") == 0 && i + 1 < argc) {
            pitchDeg = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--rot") == 0 && i + 1 < argc) {
            rotDeg = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--axis") == 0 && i + 1 < argc) {
            rotAxis = argv[++i];
        } else if (std::strcmp(argv[i], "--bg") == 0 && i + 1 < argc) {
            const char* hex = argv[++i];
            unsigned int v = 0;
            if (std::sscanf(hex, "%8x", &v) == 1) {
                bg[0] = (v >> 24) & 0xFF;
                bg[1] = (v >> 16) & 0xFF;
                bg[2] = (v >> 8) & 0xFF;
                bg[3] = v & 0xFF;
                haveBg = true;
            }
        } else if (in.empty()) {
            in = argv[i];
        }
    }
    if (in.empty()) {
        std::printf("no input model\n");
        return 2;
    }
    if (outPng.empty()) outPng = "scene3d_probe.png";

    // UTF-8 → 宽字符（LoadScene 用宽路径）
    const int wn = MultiByteToWideChar(CP_UTF8, 0, in.c_str(), int(in.size()), nullptr, 0);
    std::wstring wideIn(size_t(wn), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, in.c_str(), int(in.size()), wideIn.data(), wn);

    v233::scene3d::Scene scene;
    std::string err;
    if (!v233::scene3d::LoadScene(wideIn.c_str(), scene, &err)) {
        std::printf("load failed: %s\n", err.c_str());
        return 3;
    }

    std::printf("format     : %s\n", scene.format.c_str());
    std::printf("meshes     : %zu\n", scene.meshes.size());
    std::printf("triangles  : %u\n", scene.triangle_count);
    std::printf("materials  : %d\n", scene.material_count);
    if (!scene.meshes.empty()) {
        const auto& m0 = scene.meshes[0];
        std::printf("v0 pos/nrm/uv: %zu / %zu / %zu  idx=%zu\n", m0.positions.size(),
                    m0.normals.size(), m0.uvs.size(), m0.indices.size());
    }
    if (!scene.note.empty()) std::printf("note       : %s\n", scene.note.c_str());
    if (scene.missing_textures > 0) {
        std::printf("missing tex: %d\n", scene.missing_textures);
    }
    if (scene.bounds.valid) {
        const auto c = scene.bounds.center();
        std::printf("bounds     : center=(%.3f %.3f %.3f) radius=%.3f\n", c.x, c.y, c.z,
                    scene.bounds.radius());
    }

    if (rotDeg != 0.0) {
        if (rotAxis == "x") v233::scene3d::RotateX(scene, float(rotDeg));
        else if (rotAxis == "y") v233::scene3d::RotateY(scene, float(rotDeg));
        else if (rotAxis == "z") v233::scene3d::RotateZ(scene, float(rotDeg));
        std::printf("rotated    : %s %.0f deg\n", rotAxis.c_str(), rotDeg);
    }

    v233::scene3d::Camera cam;
    cam.yaw = float(yawDeg * 3.14159265358979 / 180.0);
    cam.pitch = float(pitchDeg * 3.14159265358979 / 180.0);

    v233::scene3d::RenderOptions opt;
    opt.width = uint32_t(size);
    opt.height = uint32_t(size);
    opt.bg_rgba = haveBg ? bg : nullptr;

    std::vector<uint8_t> bgra;
    const uint64_t t0 = GetTickCount64();
    if (!v233::scene3d::Render(scene, cam, opt, bgra, &err)) {
        std::printf("render failed: %s\n", err.c_str());
        return 4;
    }
    const uint64_t ms = GetTickCount64() - t0;
    std::printf("render     : %d x %d in %llu ms\n", size, size,
                static_cast<unsigned long long>(ms));

    // 存 PNG：SavePng 要求 RGBA，光栅器输出 BGRA，这里换一下
    std::vector<uint8_t> rgba(bgra.size());
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
        rgba[i + 0] = bgra[i + 2];
        rgba[i + 1] = bgra[i + 1];
        rgba[i + 2] = bgra[i + 0];
        rgba[i + 3] = bgra[i + 3];
    }
    const int pn = MultiByteToWideChar(CP_UTF8, 0, outPng.c_str(), int(outPng.size()), nullptr, 0);
    std::wstring wideOut(size_t(pn), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, outPng.c_str(), int(outPng.size()), wideOut.data(), pn);

    if (!v233::SavePng(rgba.data(), uint32_t(size), uint32_t(size), wideOut)) {
        std::printf("save png failed\n");
        return 5;
    }
    std::printf("saved      : %s\n", outPng.c_str());
    return 0;
}
