// scene3d_fbx.cpp — FBX 适配器（ufbx）
//
// 按文件声明修正朝向。只有动画的“模型@动作.fbx”可借用同目录的基础网格。
#include "v233/scene3d.h"
#include "v233/image_wic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "ufbx.h"

namespace v233 {
namespace scene3d {
namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr,
                                      nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), out.data(), n);
    return out;
}

bool FileExistsW(const std::wstring& p) {
    std::ifstream f(p, std::ios::binary);
    return bool(f);
}

void LoadTextureFile(const std::wstring& texPath, Material& mat) {
    std::vector<uint8_t> file;
    {
        std::ifstream f(texPath, std::ios::binary | std::ios::ate);
        if (!f) return;
        const std::streamoff n = f.tellg();
        if (n <= 0 || n > (64LL << 20)) return;
        file.resize(size_t(n));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(file.data()), n);
    }
    v233::Bitmap32 bmp;
    if (!v233::DecodeToBgra(file.data(), file.size(), 0, 0, bmp)) return;
    if (bmp.width == 0 || bmp.height == 0) return;
    mat.tex_bgra = std::move(bmp.pixels);
    mat.tex_w = int(bmp.width);
    mat.tex_h = int(bmp.height);
}

// 四级贴图查找（docs/16 §5）：绝对路径 → 相对 FBX 目录 → 同名搜索 → 放弃
std::wstring ResolveTexture(const std::wstring& baseDir, const std::string& rawName) {
    if (rawName.empty()) return {};
    const std::wstring name = Utf8ToWide(rawName);

    // 1) 文件里记的绝对路径（ufbx 已把 Windows 盘符路径转成可用的宽字符）
    if (name.size() > 2 && name[1] == L':' && FileExistsW(name)) return name;

    // 2) 相对 FBX 所在目录
    const std::wstring rel = baseDir + L"\\" + name;
    if (FileExistsW(rel)) return rel;

    // 3) 只取文件名，在 FBX 目录（含一层子目录，如 .fbm）里找
    size_t slash = name.find_last_of(L"\\/");
    const std::wstring leaf = (slash == std::wstring::npos) ? name : name.substr(slash + 1);
    const std::wstring inBase = baseDir + L"\\" + leaf;
    if (FileExistsW(inBase)) return inBase;

    // 扫一层子目录
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((baseDir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == L'.') continue;
            const std::wstring sub = baseDir + L"\\" + fd.cFileName + L"\\" + leaf;
            if (FileExistsW(sub)) {
                FindClose(h);
                return sub;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return {};
}

void Mat4FromUfbx(const ufbx_matrix& m, Mat4& out) {
    // ufbx_matrix 是列主序 (m00,m10,m20... 布局为 cols[3][4])
    out.m[0] = float(m.m00);  out.m[1] = float(m.m10);  out.m[2] = float(m.m20);  out.m[3] = 0;
    out.m[4] = float(m.m01);  out.m[5] = float(m.m11);  out.m[6] = float(m.m21);  out.m[7] = 0;
    out.m[8] = float(m.m02);  out.m[9] = float(m.m12);  out.m[10] = float(m.m22); out.m[11] = 0;
    out.m[12] = float(m.m03); out.m[13] = float(m.m13); out.m[14] = float(m.m23); out.m[15] = 1;
}

// 取材质的基色与贴图
void FillMaterial(ufbx_material* m, const std::wstring& baseDir, Material& out, int& missing) {
    if (!m) return;
    // 优先 PBR base_color，退回 FBX diffuse
    ufbx_vec3 c = m->pbr.base_color.value_vec3;
    ufbx_texture* tex = m->pbr.base_color.texture;
    if (tex == nullptr) {
        c = m->fbx.diffuse_color.value_vec3;
        tex = m->fbx.diffuse_color.texture;
    }
    out.base_color[0] = float(c.x);
    out.base_color[1] = float(c.y);
    out.base_color[2] = float(c.z);
    out.base_color[3] = 1.0f;

    if (!baseDir.empty() && tex && tex->filename.length > 0) {
        const std::wstring found = ResolveTexture(baseDir, std::string(tex->filename.data,
                                                                     tex->filename.length));
        if (!found.empty()) {
            LoadTextureFile(found, out);
        } else {
            ++missing;
        }
    }
}

}  // namespace

bool LoadFbx(const std::wstring& path, Scene& out, std::string* error, std::span<const uint8_t> bytes) {
    const std::string pathUtf8 = WideToUtf8(path);
    if (bytes.empty() && pathUtf8.empty()) {
        if (error) *error = "invalid path";
        return false;
    }

    ufbx_load_opts opts{};
    opts.generate_missing_normals = true;  // 很多模型没带法线
    // 注意：不要用 opts.target_axes。实测它的语义与直觉不符——设成全零时
    // 相当于不转换，设成合法值 (X+,Y+,Z+) 反而把本来正常的文件转躺。
    // 改为读 scene->settings.axes.up 后自己决定是否绕 X 轴旋转（见下方 axisFix）。
    ufbx_error uerr{};
    if (!bytes.empty()) {
        opts.file_format = UFBX_FILE_FORMAT_FBX;
        opts.ignore_animation = true;
        opts.ignore_embedded = true;
        opts.load_external_files = false;
        opts.node_depth_limit = 128;
        opts.temp_allocator.memory_limit = 96u << 20;
        opts.result_allocator.memory_limit = 128u << 20;
    }
    ufbx_scene* scene = bytes.empty() ? ufbx_load_file(pathUtf8.c_str(), &opts, &uerr)
                                      : ufbx_load_memory(bytes.data(), bytes.size(), &opts, &uerr);
    if (!scene) {
        if (error) *error = uerr.description.data ? uerr.description.data : "FBX parse failed";
        return false;
    }

    // Blender/Unity split exports keep animation curves in Model@Clip.fbx
    // and geometry in Model.fbx. Never recurse or follow an arbitrary path
    // embedded in an animation file. Require a shared named node.
    bool referenceMesh = false;
    if (!bytes.empty() && !scene->meshes.count) {
        ufbx_free_scene(scene);
        return false;
    }
    if (!scene->meshes.count) {
        const bool hasMotion = scene->anim_curves.count != 0;
        const size_t start = path.find_last_of(L"\\/") + 1;
        const size_t at = path.find(L'@', start);
        const size_t dot = path.find_last_of(L'.');
        if (hasMotion && at != std::wstring::npos && at > start && at + 1 < dot) {
            const std::wstring base = path.substr(0, at) + L".fbx";
            const DWORD attrs = GetFileAttributesW(base.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
                ufbx_scene* model = ufbx_load_file(WideToUtf8(base).c_str(), &opts, &uerr);
                if (model && model->meshes.count) {
                    for (size_t i = 0; i < scene->nodes.count; ++i) {
                        const auto* node = scene->nodes.data[i];
                        if (node == scene->root_node || !node->name.length) continue;
                        if (ufbx_find_node_len(model, node->name.data, node->name.length)) {
                            referenceMesh = true;
                            break;
                        }
                    }
                }
                if (referenceMesh) {
                    ufbx_free_scene(scene);
                    scene = model;
                } else if (model) {
                    ufbx_free_scene(model);
                }
            }
        }
        if (!referenceMesh) {
            if (error) *error = hasMotion
                ? "此 FBX 仅含动画。请将匹配的基础模型与动作放在同一文件夹，命名为 模型.fbx 和 模型@动作.fbx。"
                : "此 FBX 没有可预览的网格。请导出包含模型的 FBX。";
            ufbx_free_scene(scene);
            return false;
        }
    }

    size_t slash = path.find_last_of(L"\\/");
    const std::wstring baseDir = !bytes.empty() ? L"" :
        (slash == std::wstring::npos) ? L"." : path.substr(0, slash);

    // Z-up 修正：光栅器的相机是 Y-up，而部分 FBX（Blender 导出、一些游戏资产）
    // 声明 up = Z+。此时绕 X 轴 -90° 让 Z→Y（实测：源 up=Y+ 的文件不动，
    // 源 up=Z+ 的文件从"躺倒"变"直立"）。
    Mat4 axisFix;
    const ufbx_coordinate_axis srcUp = scene->settings.axes.up;
    if (srcUp == UFBX_COORDINATE_AXIS_POSITIVE_Z) {
        // [1 0 0][0 0 -1][0 1 0]：y' = z, z' = -y
        Mat4 r;
        r.m[5] = 0;  r.m[9] = 1;
        r.m[6] = -1; r.m[10] = 0;
        axisFix = r;
    } else if (srcUp == UFBX_COORDINATE_AXIS_NEGATIVE_Z) {
        Mat4 r;
        r.m[5] = 0;  r.m[9] = -1;
        r.m[6] = 1;  r.m[10] = 0;
        axisFix = r;
    }
    const bool needFix = (axisFix.m[5] != 1.0f);

    // 材质表
    out.materials.resize(scene->materials.count > 0 ? scene->materials.count : 1);
    int missing = 0;
    for (size_t i = 0; i < scene->materials.count; ++i) {
        FillMaterial(scene->materials.data[i], baseDir, out.materials[i], missing);
    }
    if (scene->materials.count == 0) {
        out.materials[0].base_color[0] = out.materials[0].base_color[1] =
            out.materials[0].base_color[2] = 0.78f;
    }
    out.missing_textures = missing;

    // 每个 mesh 的每个实例生成一个 Mesh
    for (size_t mi = 0; mi < scene->meshes.count; ++mi) {
        ufbx_mesh* um = scene->meshes.data[mi];
        if (!um || um->num_faces == 0) continue;

        const size_t instCount = std::max<size_t>(um->instances.count, 1);
        for (size_t ii = 0; ii < instCount; ++ii) {
            ufbx_node* node = um->instances.count ? um->instances.data[ii] : nullptr;
            if (um->instances.count && node && node->visible == false) continue;

            Mesh mesh;
            if (node) Mat4FromUfbx(node->geometry_to_world, mesh.transform);
            if (needFix) {
                // axisFix * mesh.transform（左乘：先转轴，再用节点变换）
                Mat4 outM;
                for (int c = 0; c < 4; ++c) {
                    for (int row = 0; row < 4; ++row) {
                        float s = 0;
                        for (int k = 0; k < 4; ++k) {
                            s += axisFix.m[k * 4 + row] * mesh.transform.m[c * 4 + k];
                        }
                        outM.m[c * 4 + row] = s;
                    }
                }
                mesh.transform = outM;
            }

            // FBX normals and UVs are indexed per polygon corner, not per
            // position. Keep each corner separate to preserve seams and hard edges.
            const size_t vcount = um->num_indices;
            if (!bytes.empty() && (vcount > 3000000 || um->num_triangles + out.triangle_count > 1000000)) {
                ufbx_free_scene(scene);
                return false;
            }
            mesh.positions.resize(vcount * 3);
            mesh.normals.resize(vcount * 3);
            const bool hasUv = um->vertex_uv.exists;
            if (hasUv) mesh.uvs.resize(vcount * 2);

            for (size_t v = 0; v < vcount; ++v) {
                const ufbx_vec3 p = ufbx_get_vertex_vec3(&um->vertex_position, v);
                mesh.positions[v * 3 + 0] = float(p.x);
                mesh.positions[v * 3 + 1] = float(p.y);
                mesh.positions[v * 3 + 2] = float(p.z);
                const ufbx_vec3 n = um->vertex_normal.exists ? ufbx_get_vertex_vec3(&um->vertex_normal, v)
                                                             : ufbx_vec3{0, 1, 0};
                mesh.normals[v * 3 + 0] = float(n.x);
                mesh.normals[v * 3 + 1] = float(n.y);
                mesh.normals[v * 3 + 2] = float(n.z);
                if (hasUv) {
                    const ufbx_vec2 t = ufbx_get_vertex_vec2(&um->vertex_uv, v);
                    mesh.uvs[v * 2 + 0] = float(t.x);
                    mesh.uvs[v * 2 + 1] = float(t.y);
                }
            }

            // 面 → 三角形（多边形用扇形三角化，ufbx 的 index 已按角排列）
            mesh.indices.reserve(um->num_triangles * 3);
            for (size_t f = 0; f < um->num_faces; ++f) {
                const ufbx_face face = um->faces.data[f];
                if (face.num_indices < 3) continue;
                const size_t begin = face.index_begin;
                for (uint32_t k = 1; k + 1 < face.num_indices; ++k) {
                    mesh.indices.push_back(uint32_t(begin));
                    mesh.indices.push_back(uint32_t(begin + k));
                    mesh.indices.push_back(uint32_t(begin + k + 1));
                }
            }
            if (mesh.indices.empty()) continue;

            // 材质：取第一个面的
            if (um->face_material.count > 0 && scene->materials.count > 0) {
                const uint32_t matIndex = um->face_material.data[0];
                mesh.material = (matIndex < scene->materials.count) ? int(matIndex) : -1;
            } else {
                mesh.material = -1;
            }

            // 包围盒（用世界坐标，否则自动取景会偏）
            for (size_t v = 0; v < vcount; ++v) {
                const Vec3 p{mesh.positions[v * 3], mesh.positions[v * 3 + 1],
                             mesh.positions[v * 3 + 2]};
                float hp[4];
                hp[0] = mesh.transform.m[0] * p.x + mesh.transform.m[4] * p.y +
                        mesh.transform.m[8] * p.z + mesh.transform.m[12];
                hp[1] = mesh.transform.m[1] * p.x + mesh.transform.m[5] * p.y +
                        mesh.transform.m[9] * p.z + mesh.transform.m[13];
                hp[2] = mesh.transform.m[2] * p.x + mesh.transform.m[6] * p.y +
                        mesh.transform.m[10] * p.z + mesh.transform.m[14];
                out.bounds.extend(Vec3{hp[0], hp[1], hp[2]});
            }

            out.triangle_count += uint32_t(mesh.triangle_count());
            out.meshes.push_back(std::move(mesh));
            if (out.triangle_count > kMaxTriangles) break;
        }
        if (out.triangle_count > kMaxTriangles) break;
    }

    out.format = "FBX";
    out.referenceMesh = referenceMesh;

    if (out.missing_textures > 0) {
        out.note = std::to_string(out.missing_textures) + " 张贴图未找到，已按白模显示";
    }
    if (referenceMesh) {
        out.note = "仅含动画，显示同目录基础模型的静态预览" +
                   (out.note.empty() ? std::string() : " · " + out.note);
    }
    if (out.meshes.empty() && error) *error = "此 FBX 没有可绘制的三角面。";
    ufbx_free_scene(scene);
    return !out.meshes.empty();
}

}  // namespace scene3d
}  // namespace v233
