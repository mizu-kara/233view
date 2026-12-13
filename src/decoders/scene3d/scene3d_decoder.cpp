// scene3d_decoder.cpp — 3D 缩略图插件（FBX / glTF / GLB / OBJ / STL）
//
// 走统一 ABI：probe 认扩展名或用头部嗅探，decode 调 core 的 scene3d 渲染。
// 插件是 /MT 且静态链 core，因为要跑在 dllhost 里。
#include <cstring>
#include <string>
#include <vector>

#include "v233/scene3d.h"
#include "v233_decoder.h"

namespace {

// 路径扩展名（小写，无点）
std::string LowerExt(const wchar_t* path) {
    if (!path) return {};
    std::wstring w(path);
    const size_t dot = w.find_last_of(L'.');
    if (dot == std::wstring::npos) return {};
    std::string out;
    for (size_t i = dot + 1; i < w.size(); ++i) {
        const wchar_t c = w[i];
        if (c > 127) return {};
        out.push_back(char(std::tolower(int(c))));
    }
    return out;
}

// 头部嗅探：FBX 有 "Kaydara FBX Binary"；glTF 有 "glTF"；STL 可能是 "solid"
int SniffScore(const uint8_t* head, size_t n) {
    if (!head || n < 4) return 0;
    if (n >= 18 && std::memcmp(head, "Kaydara FBX Binary", 18) == 0) return 95;
    if (std::memcmp(head, "glTF", 4) == 0) return 95;
    // ASCII glTF 的 JSON 头
    if (n >= 20 && std::memcmp(head, "{\"asset\"", 8) == 0) return 40;
    // ASCII STL
    if (n >= 5 && std::memcmp(head, "solid", 5) == 0) return 30;

    // OBJ 是纯文本：扫前 4KB 找标志性关键字。只在"看起来像文本"时才判，
    // 避免把二进制文件误认成 OBJ。
    const size_t probe = n < 4096 ? n : 4096;
    bool printable = true;
    for (size_t i = 0; i < probe; ++i) {
        const uint8_t c = head[i];
        if (c == 0) { printable = false; break; }          // NUL 说明是二进制
        if (c < 9 || (c > 13 && c < 32)) { printable = false; break; }
    }
    if (printable) {
        const std::string text(reinterpret_cast<const char*>(head), probe);
        // 行首关键字（带前导换行或文件开头）
        auto hasLine = [&](const char* kw) {
            const size_t len = std::strlen(kw);
            if (text.compare(0, len, kw) == 0) return true;
            std::string pat = std::string("\n") + kw;
            return text.find(pat) != std::string::npos;
        };
        if (hasLine("v ") || hasLine("f ") || hasLine("mtllib ") || hasLine("usemtl ")) {
            return 45;  // OBJ 特征（很低的分，只够赢过"无人认领"）
        }
    }
    return 0;
}

int Probe(const uint8_t* head, size_t n) {
    const int sniff = SniffScore(head, n);
    return sniff;
}

v233_status Decode(const v233_request* req, v233_result* out) {
    if (!req || !out) return V233_ERR_INTERNAL;
    if (!req->path) return V233_ERR_UNSUPPORTED;  // 走流时没有路径，无法解析 3D

    const uint32_t target = req->target_longest > 0 ? req->target_longest : 256;
    // 缩略图是方形的：先按方形容器渲染，再由调用方按需缩放
    const uint32_t side = target;

    v233::scene3d::Scene scene;
    std::string err;
    if (!v233::scene3d::LoadScene(req->path, scene, &err)) {
        std::snprintf(out->error, sizeof(out->error), "%s", err.c_str());
        return V233_ERR_FORMAT;
    }
    if (scene.triangle_count > v233::scene3d::kMaxTriangles) {
        std::snprintf(out->error, sizeof(out->error), "模型面数过多（%u），已跳过",
                      scene.triangle_count);
        return V233_ERR_TOO_LARGE;
    }

    v233::scene3d::Camera cam;
    v233::scene3d::RenderOptions opt;
    opt.width = side;
    opt.height = side;
    opt.bg_rgba = nullptr;  // 透明底，资源管理器按缩略图惯例处理

    std::vector<uint8_t> bgra;
    if (!v233::scene3d::Render(scene, cam, opt, bgra, &err)) {
        std::snprintf(out->error, sizeof(out->error), "%s", err.c_str());
        return V233_ERR_INTERNAL;
    }

    // 拷进宿主分配器（跨模块绝不能自己 free）
    const size_t bytes = size_t(side) * side * 4;
    uint8_t* dst = static_cast<uint8_t*>(req->alloc(req->alloc_user, bytes));
    if (!dst) return V233_ERR_OOM;
    // 光栅器输出 BGRA 非预乘；ABI 要求 PBGRA
    for (size_t i = 0; i < size_t(side) * side; ++i) {
        const uint8_t a = bgra[i * 4 + 3];
        dst[i * 4 + 0] = uint8_t((bgra[i * 4 + 0] * a + 127) / 255);
        dst[i * 4 + 1] = uint8_t((bgra[i * 4 + 1] * a + 127) / 255);
        dst[i * 4 + 2] = uint8_t((bgra[i * 4 + 2] * a + 127) / 255);
        dst[i * 4 + 3] = a;
    }

    out->image.width = side;
    out->image.height = side;
    out->image.stride = side * 4;
    out->image.pixels = dst;

    std::snprintf(out->format, sizeof(out->format), "%s", scene.format.c_str());
    out->page_count = 1;
    out->page_index = 0;
    const int lc = int(scene.meshes.size());
    out->layer_count = lc;
    std::snprintf(out->note, sizeof(out->note), "%u 三角形 · %d 网格%s%s",
                  scene.triangle_count, lc, scene.note.empty() ? "" : " · ",
                  scene.note.empty() ? "" : scene.note.c_str());
    return V233_OK;
}

const v233_decoder_v1 kDecoder = {
    V233_DECODER_ABI,
    sizeof(v233_decoder_v1),
    "scene3d",
    "3D 模型",
    "fbx;glb;gltf;obj;stl",
    &Probe,
    &Decode,
};

}  // namespace

extern "C" __declspec(dllexport) const v233_decoder_v1* v233_decoder_entry(void) {
    return &kDecoder;
}
