// scene3d_obj.cpp — OBJ + MTL 适配器（自己实现，不依赖第三方）
//
// OBJ 格式足够简单（v / vt / vn / f / mtllib / usemtl），自己写比引入
// tinyobjloader 更可控——后者在 MSVC 下会撞 constexpr 编译错误。
//
// 支持：负索引、多边形扇形三角化、v/vt/vn 任意组合、MTL 的 Kd 与 map_Kd。
#include "v233/scene3d.h"
#include "v233/image_wic.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace v233 {
namespace scene3d {
namespace {

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr,
                                      nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

bool ReadTextFile(const std::wstring& path, std::string& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff n = f.tellg();
    if (n <= 0 || n > (128LL << 20)) return false;
    out.resize(size_t(n));
    f.seekg(0);
    f.read(out.data(), n);
    return true;
}

void LoadTextureFile(const std::wstring& p, Material& mat) {
    std::vector<uint8_t> file;
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return;
    const std::streamoff n = f.tellg();
    if (n <= 0 || n > (64LL << 20)) return;
    file.resize(size_t(n));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(file.data()), n);
    v233::Bitmap32 bmp;
    if (!v233::DecodeToBgra(file.data(), file.size(), 0, 0, bmp)) return;
    if (bmp.width == 0 || bmp.height == 0) return;
    mat.tex_bgra = std::move(bmp.pixels);
    mat.tex_w = int(bmp.width);
    mat.tex_h = int(bmp.height);
}

std::wstring ResolveTexture(const std::wstring& baseDir, const std::string& name) {
    if (name.empty()) return {};
    std::wstring w = Utf8ToWide(name);
    // 反斜杠归一
    std::replace(w.begin(), w.end(), L'/', L'\\');
    // 绝对路径
    if (w.size() > 2 && w[1] == L':') {
        std::ifstream f(w, std::ios::binary);
        if (f) return w;
    }
    const std::wstring direct = baseDir + L"\\" + w;
    {
        std::ifstream f(direct, std::ios::binary);
        if (f) return direct;
    }
    // 只取文件名
    size_t slash = w.find_last_of(L"\\/");
    const std::wstring leaf = (slash == std::wstring::npos) ? w : w.substr(slash + 1);
    const std::wstring alt = baseDir + L"\\" + leaf;
    std::ifstream f2(alt, std::ios::binary);
    if (f2) return alt;
    return {};
}

// ---------------- MTL ----------------
struct MtlEntry {
    float kd[3] = {0.78f, 0.78f, 0.80f};
    float d = 1.0f;
    std::string mapKd;
};

void ParseMtl(const std::string& text, std::unordered_map<std::string, MtlEntry>& out) {
    std::istringstream in(text);
    std::string line;
    MtlEntry cur;
    bool has = false;
    auto flush = [&] {
        if (has) out[/*名字在下面按行存*/ std::string()] = cur;
    };
    (void)flush;
    std::string curName;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string kw;
        ls >> kw;
        if (kw == "newmtl") {
            if (has && !curName.empty()) out[curName] = cur;
            cur = MtlEntry{};
            has = true;
            std::getline(ls, curName);
            curName = Trim(curName);
        } else if (kw == "Kd") {
            ls >> cur.kd[0] >> cur.kd[1] >> cur.kd[2];
        } else if (kw == "d" || kw == "Tr") {
            float v = 1.0f;
            ls >> v;
            cur.d = (kw == "Tr") ? (1.0f - v) : v;
        } else if (kw == "map_Kd") {
            std::string rest;
            std::getline(ls, rest);
            rest = Trim(rest);
            // 去掉可能的选项（-s / -o 等），取最后一个 token 当文件名
            size_t sp = rest.find_last_of(' ');
            cur.mapKd = (sp == std::string::npos) ? rest : rest.substr(sp + 1);
        }
    }
    if (has && !curName.empty()) out[curName] = cur;
}

// ---------------- OBJ ----------------
struct ObjIndex {
    int v = -1, vt = -1, vn = -1;
};

// 解析 "1/2/3" / "1//3" / "1/2" / "1"，支持负索引
ObjIndex ParseTriple(const std::string& s, size_t vCount, size_t vtCount, size_t vnCount) {
    ObjIndex idx;
    int parts[3] = {0, 0, 0};
    int p = 0;
    std::string cur;
    for (size_t i = 0; i <= s.size(); ++i) {
        const char c = (i < s.size()) ? s[i] : '/';
        if (c == '/' || i == s.size()) {
            if (p < 3 && !cur.empty()) parts[p] = std::atoi(cur.c_str());
            ++p;
            cur.clear();
            if (p >= 3) break;
        } else {
            cur.push_back(c);
        }
    }
    auto resolve = [](int raw, size_t count) -> int {
        if (raw == 0) return -1;
        if (raw > 0) return raw - 1;
        return int(count) + raw;  // 负索引：-1 表示最后一个
    };
    idx.v = resolve(parts[0], vCount);
    idx.vt = resolve(parts[1], vtCount);
    idx.vn = resolve(parts[2], vnCount);
    return idx;
}

}  // namespace

bool LoadObj(const std::wstring& path, Scene& out, std::string* error, std::span<const uint8_t> bytes) {
    std::string text;
    if (!bytes.empty()) {
        if (bytes.size() > (8u << 20)) return false;
        text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    } else if (!ReadTextFile(path, text)) {
        if (error) *error = "cannot read OBJ";
        return false;
    }

    size_t slash = path.find_last_of(L"\\/");
    const std::wstring baseDir = (slash == std::wstring::npos) ? L"." : path.substr(0, slash);

    std::vector<float> v;   // 3/顶点
    std::vector<float> vt;  // 2/顶点
    std::vector<float> vn;  // 3/顶点
    std::unordered_map<std::string, MtlEntry> mtls;
    std::vector<Material> materialList;
    std::unordered_map<std::string, int> materialIndex;
    int curMaterial = -1;

    // 每个 usemtl 段一个 Mesh
    struct Seg {
        Mesh mesh;
        int material = -1;
    };
    std::vector<Seg> segs;

    auto beginSeg = [&](int mat) {
        segs.emplace_back();
        segs.back().material = mat;
    };
    beginSeg(-1);  // 默认段

    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string kw;
        ls >> kw;

        if (kw == "v") {
            float x = 0, y = 0, z = 0;
            ls >> x >> y >> z;
            v.push_back(x); v.push_back(y); v.push_back(z);
        } else if (kw == "vt") {
            float u = 0, w = 0;
            ls >> u >> w;
            vt.push_back(u); vt.push_back(w);
        } else if (kw == "vn") {
            float x = 0, y = 0, z = 0;
            ls >> x >> y >> z;
            vn.push_back(x); vn.push_back(y); vn.push_back(z);
        } else if (kw == "mtllib" && bytes.empty()) {
            std::string name;
            std::getline(ls, name);
            name = Trim(name);
            const std::wstring mtlPath = ResolveTexture(baseDir, name);
            std::string mtlText;
            if (!mtlPath.empty() && ReadTextFile(mtlPath, mtlText)) {
                ParseMtl(mtlText, mtls);
            }
        } else if (kw == "usemtl") {
            std::string name;
            std::getline(ls, name);
            name = Trim(name);
            auto it = materialIndex.find(name);
            if (it == materialIndex.end()) {
                Material m;
                auto mt = mtls.find(name);
                if (mt != mtls.end()) {
                    m.base_color[0] = mt->second.kd[0];
                    m.base_color[1] = mt->second.kd[1];
                    m.base_color[2] = mt->second.kd[2];
                    m.base_color[3] = mt->second.d;
                    if (!mt->second.mapKd.empty()) {
                        const std::wstring tex = ResolveTexture(baseDir, mt->second.mapKd);
                        if (!tex.empty()) LoadTextureFile(tex, m);
                        else ++out.missing_textures;
                    }
                }
                materialIndex[name] = int(materialList.size());
                materialList.push_back(m);
                curMaterial = materialIndex[name];
            } else {
                curMaterial = it->second;
            }
            beginSeg(curMaterial);
        } else if (kw == "f") {
            std::vector<ObjIndex> face;
            std::string tok;
            while (ls >> tok) {
                face.push_back(ParseTriple(tok, v.size() / 3, vt.size() / 2, vn.size() / 3));
            }
            if (face.size() < 3) continue;
            Seg& seg = segs.back();
            // 扇形三角化
            for (size_t k = 1; k + 1 < face.size(); ++k) {
                for (const ObjIndex& idx : {face[0], face[k], face[k + 1]}) {
                    seg.mesh.indices.push_back(uint32_t(seg.mesh.positions.size() / 3));
                    const size_t vi = size_t(std::max(0, idx.v)) * 3;
                    if (vi + 2 < v.size()) {
                        seg.mesh.positions.push_back(v[vi]);
                        seg.mesh.positions.push_back(v[vi + 1]);
                        seg.mesh.positions.push_back(v[vi + 2]);
                    } else {
                        seg.mesh.positions.insert(seg.mesh.positions.end(), {0.f, 0.f, 0.f});
                    }
                    if (idx.vn >= 0) {
                        const size_t ni = size_t(idx.vn) * 3;
                        if (ni + 2 < vn.size()) {
                            seg.mesh.normals.push_back(vn[ni]);
                            seg.mesh.normals.push_back(vn[ni + 1]);
                            seg.mesh.normals.push_back(vn[ni + 2]);
                        }
                    }
                    if (idx.vt >= 0) {
                        const size_t ti = size_t(idx.vt) * 2;
                        if (ti + 1 < vt.size()) {
                            seg.mesh.uvs.push_back(vt[ti]);
                            seg.mesh.uvs.push_back(vt[ti + 1]);
                        }
                    }
                }
            }
        }
    }

    // 组装
    out.materials = std::move(materialList);
    if (out.materials.empty()) {
        out.materials.emplace_back();
        out.materials[0].base_color[0] = out.materials[0].base_color[1] =
            out.materials[0].base_color[2] = 0.78f;
    }

    for (Seg& seg : segs) {
        if (seg.mesh.indices.empty()) continue;
        seg.mesh.material = seg.material;

        // 法线或 UV 不完整时丢掉整组，避免错位采样
        if (seg.mesh.normals.size() != seg.mesh.positions.size()) {
            seg.mesh.normals.assign(seg.mesh.positions.size(), 0.0f);
            for (size_t t = 0; t + 8 < seg.mesh.positions.size(); t += 9) {
                const float* a = &seg.mesh.positions[t];
                const float* b = &seg.mesh.positions[t + 3];
                const float* c = &seg.mesh.positions[t + 6];
                float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                float w[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                float n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2],
                              u[0] * w[1] - u[1] * w[0]};
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len > 1e-8f) { n[0] /= len; n[1] /= len; n[2] /= len; }
                for (int k = 0; k < 3; ++k) {
                    seg.mesh.normals[t + k * 3 + 0] = n[0];
                    seg.mesh.normals[t + k * 3 + 1] = n[1];
                    seg.mesh.normals[t + k * 3 + 2] = n[2];
                }
            }
        }
        if (seg.mesh.uvs.size() / 2 != seg.mesh.positions.size() / 3) {
            seg.mesh.uvs.clear();
        }

        for (size_t i = 0; i + 2 < seg.mesh.positions.size(); i += 3) {
            out.bounds.extend(Vec3{seg.mesh.positions[i], seg.mesh.positions[i + 1],
                                   seg.mesh.positions[i + 2]});
        }
        out.triangle_count += uint32_t(seg.mesh.triangle_count());
        out.meshes.push_back(std::move(seg.mesh));
        if (out.triangle_count > kMaxTriangles) break;
    }

    out.format = "OBJ";
    if (out.missing_textures > 0) {
        out.note = std::to_string(out.missing_textures) + " 张贴图未找到，已按白模显示";
    }
    return !out.meshes.empty();
}

}  // namespace scene3d
}  // namespace v233
