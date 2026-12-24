// scene3d_load.cpp — 格式分派 + STL 解析
//
// 各格式适配器分散在 scene3d_*.cpp；这里只做扩展名分派与最简单的 STL。
#include "v233/scene3d.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace v233 {
namespace scene3d {
namespace detail {

std::string LowerExt(const std::wstring& path) {
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return {};
    std::wstring ext = path.substr(dot + 1);
    std::string out;
    out.reserve(ext.size());
    for (wchar_t c : ext) out.push_back(char(std::tolower(int(c) & 0xFF)));
    return out;
}

bool ReadWhole(const std::wstring& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff n = f.tellg();
    if (n <= 0 || n > (256LL << 20)) return false;
    out.resize(size_t(n));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), n);
    return f.good() || f.eof();
}

}  // namespace detail

namespace {

// 把一组顶点塞进 Scene 的一个 Mesh
int PushMesh(Scene& scene, Mesh&& mesh) {
    scene.triangle_count += uint32_t(mesh.triangle_count());
    scene.meshes.push_back(std::move(mesh));
    return int(scene.meshes.size()) - 1;
}

// STL：二进制（80 字节头 + uint32 面数 + 每面 50 字节）或 ASCII
bool LoadStl(const std::wstring& path, Scene& out, std::string* error, std::span<const uint8_t> data) {
    std::vector<uint8_t> file;
    if (data.empty() && detail::ReadWhole(path, file)) data = file;
    if (data.size() < 84) {
        if (error) *error = "cannot read STL";
        return false;
    }

    // 判据：文件头以 "solid" 开头且大小不等于 84+50*n → ASCII
    const bool headerSaysSolid = data.size() >= 5 && std::memcmp(data.data(), "solid", 5) == 0;
    uint32_t triCount = 0;
    std::memcpy(&triCount, data.data() + 80, 4);
    const bool binaryPlausible = (uint64_t(84) + uint64_t(triCount) * 50 == data.size());

    Mesh mesh;
    mesh.material = -1;

    if (!headerSaysSolid || binaryPlausible) {
        if (!binaryPlausible) {
            if (error) *error = "STL size mismatch";
            return false;
        }
        if (triCount > kMaxTriangles) {
            if (error) *error = "STL too large";
            return false;
        }
        mesh.positions.reserve(size_t(triCount) * 9);
        mesh.normals.reserve(size_t(triCount) * 9);
        mesh.indices.reserve(size_t(triCount) * 3);
        const uint8_t* p = data.data() + 84;
        for (uint32_t i = 0; i < triCount; ++i) {
            float n[3];
            std::memcpy(n, p, 12);
            p += 12;
            for (int v = 0; v < 3; ++v) {
                float xyz[3];
                std::memcpy(xyz, p, 12);
                p += 12;
                mesh.indices.push_back(uint32_t(mesh.positions.size() / 3));
                mesh.positions.push_back(xyz[0]);
                mesh.positions.push_back(xyz[1]);
                mesh.positions.push_back(xyz[2]);
                mesh.normals.push_back(n[0]);
                mesh.normals.push_back(n[1]);
                mesh.normals.push_back(n[2]);
            }
            p += 2;  // attribute byte count
        }
    } else {
        // ASCII：逐词扫描 "vertex x y z"
        const std::string text(reinterpret_cast<const char*>(data.data()), data.size());
        size_t pos = 0;
        std::vector<float> verts;
        while ((pos = text.find("vertex", pos)) != std::string::npos) {
            pos += 6;
            float x = 0, y = 0, z = 0;
            if (std::sscanf(text.c_str() + pos, "%f %f %f", &x, &y, &z) == 3) {
                verts.push_back(x);
                verts.push_back(y);
                verts.push_back(z);
            }
        }
        if (verts.size() < 9) {
            if (error) *error = "ASCII STL has no triangles";
            return false;
        }
        const size_t vn = verts.size() / 3;
        mesh.positions = verts;
        mesh.indices.reserve(vn);
        for (size_t i = 0; i < vn; ++i) mesh.indices.push_back(uint32_t(i));
        // 法线由光栅器按顶点顺序退化处理：这里按面法线补
        mesh.normals.resize(verts.size());
        for (size_t t = 0; t + 2 < vn; t += 3) {
            const float* a = &verts[t * 3];
            const float* b = &verts[(t + 1) * 3];
            const float* c = &verts[(t + 2) * 3];
            float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            float v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                          u[0] * v[1] - u[1] * v[0]};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 1e-8f) { n[0] /= len; n[1] /= len; n[2] /= len; }
            for (int k = 0; k < 3; ++k) {
                std::memcpy(&mesh.normals[(t + k) * 3], n, sizeof(n));
            }
        }
    }

    // 包围盒
    for (size_t i = 0; i + 2 < mesh.positions.size(); i += 3) {
        out.bounds.extend(Vec3{mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]});
    }
    out.format = "STL";
    PushMesh(out, std::move(mesh));
    return true;
}

}  // namespace

namespace {

// 修复法线方向：顶点法线若与所属面的几何法线反向，说明模型法线数据不一致
// （常见于从别的引擎导出的资产）。白模渲染时这种不一致会直接表现为
// 「表面一片明暗斑块」，所以加载时统一修一次。
// 只翻转真正反向的，平滑法线（与面法线同侧但有小夹角）保持不动。
void FixNormalDirections(Scene& scene) {
    for (Mesh& mesh : scene.meshes) {
        const size_t vcount = mesh.vertex_count();
        if (mesh.normals.size() != mesh.positions.size() || vcount == 0) continue;
        const size_t triCount = mesh.indices.size() / 3;
        for (size_t t = 0; t < triCount; ++t) {
            const uint32_t i0 = mesh.indices[t * 3];
            const uint32_t i1 = mesh.indices[t * 3 + 1];
            const uint32_t i2 = mesh.indices[t * 3 + 2];
            if (i0 >= vcount || i1 >= vcount || i2 >= vcount) continue;
            const float* p0 = &mesh.positions[i0 * 3];
            const float* p1 = &mesh.positions[i1 * 3];
            const float* p2 = &mesh.positions[i2 * 3];
            const float ux = p1[0] - p0[0], uy = p1[1] - p0[1], uz = p1[2] - p0[2];
            const float vx = p2[0] - p0[0], vy = p2[1] - p0[1], vz = p2[2] - p0[2];
            float fx = uy * vz - uz * vy;
            float fy = uz * vx - ux * vz;
            float fz = ux * vy - uy * vx;
            const float len = std::sqrt(fx * fx + fy * fy + fz * fz);
            if (len < 1e-12f) continue;  // 退化三角形
            fx /= len; fy /= len; fz /= len;
            for (uint32_t idx : {i0, i1, i2}) {
                float* n = &mesh.normals[idx * 3];
                const float d = n[0] * fx + n[1] * fy + n[2] * fz;
                if (d < 0.0f) {
                    n[0] = -n[0];
                    n[1] = -n[1];
                    n[2] = -n[2];
                }
            }
        }
    }
}

}  // namespace

bool Is3DExtension(const std::string& ext) {
    return ext == "fbx" || ext == "glb" || ext == "gltf" || ext == "obj" || ext == "stl";
}

// 各格式适配器（定义在 scene3d_fbx.cpp / scene3d_gltf.cpp / scene3d_obj.cpp）
bool LoadFbx(const std::wstring&, Scene&, std::string*, std::span<const uint8_t>);
bool LoadGltf(const std::wstring&, Scene&, std::string*, std::span<const uint8_t>);
bool LoadObj(const std::wstring&, Scene&, std::string*, std::span<const uint8_t>);

static bool LoadSceneImpl(const std::wstring& wpath, const std::string& ext,
                          std::span<const uint8_t> bytes, Scene& out, std::string* error) {
    bool ok = false;
    if (ext == "stl") {
        ok = LoadStl(wpath, out, error, bytes);
    } else if (ext == "fbx") {
        ok = LoadFbx(wpath, out, error, bytes);
    } else if (ext == "glb" || ext == "gltf") {
        ok = LoadGltf(wpath, out, error, bytes);
    } else if (ext == "obj") {
        ok = LoadObj(wpath, out, error, bytes);
    } else {
        if (error) *error = ("unsupported 3D extension: " + ext);
        return false;
    }

    if (ok) {
        out.material_count = int(out.materials.size());
        if (out.empty()) {
            if (error) *error = "no geometry in file";
            ok = false;
        } else {
            FixNormalDirections(out);  // 白模下法线不一致会变成明暗斑块
        }
    }
    return ok;
}

bool LoadScene(const wchar_t* path, Scene& out, std::string* error) {
    out.clear();
    if (!path || !*path) {
        if (error) *error = "empty path";
        return false;
    }
    const std::wstring wpath(path);
    const std::string ext = detail::LowerExt(wpath);
    if (ext.empty()) {
        if (error) *error = "no extension";
        return false;
    }
    return LoadSceneImpl(wpath, ext, {}, out, error);
}

bool LoadSceneFromMemory(std::span<const uint8_t> bytes, const std::string& ext, Scene& out) {
    out.clear();
    if (bytes.empty() || bytes.size() > (32u << 20)) return false;
    return LoadSceneImpl({}, ext, bytes, out, nullptr);
}

}  // namespace scene3d
}  // namespace v233
