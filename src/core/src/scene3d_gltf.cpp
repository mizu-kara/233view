// scene3d_gltf.cpp — glTF / GLB 适配器（cgltf）
//
// 两类贴图都要处理：GLB 的内嵌 bufferView、以及外部 .png/.jpg 文件。
// Draco 压缩的模型直接报错，不静默失败。
#include "v233/scene3d.h"
#include "v233/image_wic.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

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

void DecodeImageBytes(const uint8_t* data, size_t size, Material& mat) {
    if (!data || size == 0) return;
    v233::Bitmap32 bmp;
    if (!v233::DecodeToBgra(data, size, 0, 0, bmp)) return;
    if (bmp.width == 0 || bmp.height == 0) return;
    mat.tex_bgra = std::move(bmp.pixels);
    mat.tex_w = int(bmp.width);
    mat.tex_h = int(bmp.height);
}

void LoadTextureFile(const std::wstring& p, Material& mat) {
    std::vector<uint8_t> file;
    {
        std::ifstream f(p, std::ios::binary | std::ios::ate);
        if (!f) return;
        const std::streamoff n = f.tellg();
        if (n <= 0 || n > (64LL << 20)) return;
        file.resize(size_t(n));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(file.data()), n);
    }
    DecodeImageBytes(file.data(), file.size(), mat);
}

// glTF 的矩阵是列主序 16 float
void Mat4FromCgltf(const cgltf_float* m, Mat4& out) {
    for (int i = 0; i < 16; ++i) out.m[i] = float(m[i]);
}

Mat4 Identity() { return Mat4{}; }

Mat4 MulM(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[c * 4 + k];
            r.m[c * 4 + row] = s;
        }
    }
    return r;
}

// 从 node 的 TRS 或 matrix 得到局部变换
Mat4 LocalTransform(const cgltf_node* node) {
    if (node->has_matrix) {
        Mat4 m;
        Mat4FromCgltf(node->matrix, m);
        return m;
    }
    const float tx = node->has_translation ? node->translation[0] : 0.0f;
    const float ty = node->has_translation ? node->translation[1] : 0.0f;
    const float tz = node->has_translation ? node->translation[2] : 0.0f;
    const float rx = node->has_rotation ? node->rotation[0] : 0.0f;
    const float ry = node->has_rotation ? node->rotation[1] : 0.0f;
    const float rz = node->has_rotation ? node->rotation[2] : 0.0f;
    const float rw = node->has_rotation ? node->rotation[3] : 1.0f;
    const float sx = node->has_scale ? node->scale[0] : 1.0f;
    const float sy = node->has_scale ? node->scale[1] : 1.0f;
    const float sz = node->has_scale ? node->scale[2] : 1.0f;

    // 四元数 → 旋转矩阵
    const float xx = rx * rx, yy = ry * ry, zz = rz * rz;
    const float xy = rx * ry, xz = rx * rz, yz = ry * rz;
    const float wx = rw * rx, wy = rw * ry, wz = rw * rz;
    Mat4 m;
    m.m[0] = (1 - 2 * (yy + zz)) * sx;
    m.m[1] = (2 * (xy + wz)) * sx;
    m.m[2] = (2 * (xz - wy)) * sx;
    m.m[4] = (2 * (xy - wz)) * sy;
    m.m[5] = (1 - 2 * (xx + zz)) * sy;
    m.m[6] = (2 * (yz + wx)) * sy;
    m.m[8] = (2 * (xz + wy)) * sz;
    m.m[9] = (2 * (yz - wx)) * sz;
    m.m[10] = (1 - 2 * (xx + yy)) * sz;
    m.m[12] = tx;
    m.m[13] = ty;
    m.m[14] = tz;
    return m;
}

struct GltfCtx {
    const cgltf_data* data = nullptr;
    const std::wstring* baseDir = nullptr;
    Scene* scene = nullptr;
    int missingTextures = 0;
    int materialBase = 0;  // out.materials 里本文件的起始偏移
};

// 解析材质（颜色 + 贴图）
void BuildMaterials(GltfCtx& ctx) {
    const cgltf_data* d = ctx.data;
    const size_t n = std::max<size_t>(d->materials_count, 1);
    ctx.materialBase = int(ctx.scene->materials.size());
    ctx.scene->materials.resize(ctx.scene->materials.size() + n);

    for (size_t i = 0; i < d->materials_count; ++i) {
        const cgltf_material* gm = &d->materials[i];
        Material& m = ctx.scene->materials[ctx.materialBase + i];
        const cgltf_pbr_metallic_roughness* pbr = &gm->pbr_metallic_roughness;
        // cgltf 会把缺省值填成 1.0，直接读即可
        m.base_color[0] = pbr->base_color_factor[0];
        m.base_color[1] = pbr->base_color_factor[1];
        m.base_color[2] = pbr->base_color_factor[2];
        m.base_color[3] = pbr->base_color_factor[3];
        const cgltf_texture_view& view = pbr->base_color_texture;
        if (ctx.baseDir && view.texture && view.texture->image) {
            const cgltf_image* img = view.texture->image;
            if (img->buffer_view && img->buffer_view->buffer->data) {
                // GLB 内嵌
                const uint8_t* p = static_cast<const uint8_t*>(img->buffer_view->buffer->data) +
                                   img->buffer_view->offset;
                DecodeImageBytes(p, img->buffer_view->size, m);
            } else if (img->uri && std::strlen(img->uri) > 0) {
                const std::wstring rel = *ctx.baseDir + L"\\" + Utf8ToWide(img->uri);
                LoadTextureFile(rel, m);
            }
            if (!m.has_texture()) ++ctx.missingTextures;
        }
    }
    if (d->materials_count == 0) {
        Material& m = ctx.scene->materials[ctx.materialBase];
        m.base_color[0] = m.base_color[1] = m.base_color[2] = 0.78f;
    }
}

// 读一个 accessor 的 float 数据（只处理 float 标量/vec2/vec3）
bool ReadAccessorFloats(const cgltf_accessor* acc, int comps, std::vector<float>& out) {
    if (!acc) return false;
    out.resize(acc->count * size_t(comps));
    for (size_t i = 0; i < acc->count; ++i) {
        float tmp[4] = {0, 0, 0, 0};
        if (cgltf_accessor_read_float(acc, i, tmp, comps) == 0) return false;
        for (int c = 0; c < comps; ++c) out[i * size_t(comps) + size_t(c)] = tmp[c];
    }
    return true;
}

void EmitPrimitive(GltfCtx& ctx, const cgltf_primitive& prim, const Mat4& world) {
    if (prim.type != cgltf_primitive_type_triangles) return;

    const cgltf_accessor* posAcc = nullptr;
    const cgltf_accessor* nrmAcc = nullptr;
    const cgltf_accessor* uvAcc = nullptr;
    for (size_t a = 0; a < prim.attributes_count; ++a) {
        const cgltf_attribute& at = prim.attributes[a];
        if (at.type == cgltf_attribute_type_position) posAcc = at.data;
        else if (at.type == cgltf_attribute_type_normal) nrmAcc = at.data;
        else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) uvAcc = at.data;
    }
    if (!posAcc) return;

    Mesh mesh;
    mesh.transform = world;
    if (!ReadAccessorFloats(posAcc, 3, mesh.positions)) return;
    const size_t vcount = mesh.positions.size() / 3;
    if (vcount == 0) return;

    if (nrmAcc && ReadAccessorFloats(nrmAcc, 3, mesh.normals)) {
        if (mesh.normals.size() != mesh.positions.size()) mesh.normals.clear();
    }
    if (uvAcc) {
        if (!ReadAccessorFloats(uvAcc, 2, mesh.uvs)) mesh.uvs.clear();
    }

    if (prim.indices) {
        mesh.indices.resize(prim.indices->count);
        for (size_t i = 0; i < prim.indices->count; ++i) {
            mesh.indices[i] = uint32_t(cgltf_accessor_read_index(prim.indices, i));
        }
    } else {
        mesh.indices.resize(vcount);
        for (size_t i = 0; i < vcount; ++i) mesh.indices[i] = uint32_t(i);
    }

    if (mesh.normals.empty()) {
        mesh.normals.assign(mesh.positions.size(), 0.0f);
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const uint32_t i0 = mesh.indices[t], i1 = mesh.indices[t + 1], i2 = mesh.indices[t + 2];
            if (i0 >= vcount || i1 >= vcount || i2 >= vcount) continue;
            const float* a = &mesh.positions[i0 * 3];
            const float* b = &mesh.positions[i1 * 3];
            const float* c = &mesh.positions[i2 * 3];
            float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            float v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                          u[0] * v[1] - u[1] * v[0]};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 1e-8f) { n[0] /= len; n[1] /= len; n[2] /= len; }
            for (uint32_t idx : {i0, i1, i2}) {
                mesh.normals[idx * 3 + 0] = n[0];
                mesh.normals[idx * 3 + 1] = n[1];
                mesh.normals[idx * 3 + 2] = n[2];
            }
        }
    }

    mesh.material = prim.material
                        ? int(ctx.materialBase) + int(prim.material - ctx.data->materials)
                        : -1;

    // 世界坐标包围盒
    for (size_t v = 0; v < vcount; ++v) {
        const float x = mesh.positions[v * 3], y = mesh.positions[v * 3 + 1],
                    z = mesh.positions[v * 3 + 2];
        const float wx = world.m[0] * x + world.m[4] * y + world.m[8] * z + world.m[12];
        const float wy = world.m[1] * x + world.m[5] * y + world.m[9] * z + world.m[13];
        const float wz = world.m[2] * x + world.m[6] * y + world.m[10] * z + world.m[14];
        ctx.scene->bounds.extend(Vec3{wx, wy, wz});
    }

    ctx.scene->triangle_count += uint32_t(mesh.triangle_count());
    ctx.scene->meshes.push_back(std::move(mesh));
}

void WalkNode(GltfCtx& ctx, const cgltf_node* node, const Mat4& parent, int depth = 0) {
    if (!ctx.baseDir && depth > 128) return;
    if (!node || ctx.scene->triangle_count > kMaxTriangles) return;
    const Mat4 world = MulM(parent, LocalTransform(node));
    if (node->mesh) {
        for (size_t p = 0; p < node->mesh->primitives_count; ++p) {
            EmitPrimitive(ctx, node->mesh->primitives[p], world);
            if (ctx.scene->triangle_count > kMaxTriangles) return;
        }
    }
    for (size_t c = 0; c < node->children_count; ++c) {
        WalkNode(ctx, node->children[c], world, depth + 1);
    }
}

}  // namespace

bool LoadGltf(const std::wstring& path, Scene& out, std::string* error, std::span<const uint8_t> bytes) {
    const std::string pathUtf8 = WideToUtf8(path);
    if (bytes.empty() && pathUtf8.empty()) {
        if (error) *error = "invalid path";
        return false;
    }

    cgltf_options opts{};
    cgltf_data* data = nullptr;
    const auto parsed = bytes.empty() ? cgltf_parse_file(&opts, pathUtf8.c_str(), &data)
                                      : cgltf_parse(&opts, bytes.data(), bytes.size(), &data);
    if (parsed != cgltf_result_success) {
        if (error) *error = "glTF parse failed";
        return false;
    }
    // 空路径禁止 cgltf 打开外置文件，匿名流只使用 GLB 数据块或内嵌的 data URI。
    if (!bytes.empty()) {
        size_t remaining = bytes.size();
        for (size_t i = 0; i < data->buffers_count; ++i) {
            const auto& b = data->buffers[i];
            if (b.size > remaining || (!b.uri && (i != 0 || !data->bin)) ||
                (b.uri && (!std::strchr(b.uri, ',') || std::strlen(std::strchr(b.uri, ',') + 1) < (b.size * 4 + 2) / 3))) {
                cgltf_free(data);
                return false;
            }
            remaining -= b.size;
        }
        for (size_t i = 0; i < data->accessors_count; ++i) {
            if (data->accessors[i].count > 3000000) { cgltf_free(data); return false; }
        }
    }
    if (cgltf_load_buffers(&opts, data, bytes.empty() ? pathUtf8.c_str() : nullptr) != cgltf_result_success ||
        (!bytes.empty() && cgltf_validate(data) != cgltf_result_success)) {
        cgltf_free(data);
        if (error) *error = "glTF buffers failed (Draco-compressed models are not supported)";
        return false;
    }

    size_t slash = path.find_last_of(L"\\/");
    const std::wstring baseDir = (slash == std::wstring::npos) ? L"." : path.substr(0, slash);

    GltfCtx ctx;
    ctx.data = data;
    ctx.baseDir = bytes.empty() ? &baseDir : nullptr;
    ctx.scene = &out;
    BuildMaterials(ctx);

    const Mat4 identity = Identity();
    if (data->scene) {
        for (size_t i = 0; i < data->scene->nodes_count; ++i) {
            WalkNode(ctx, data->scene->nodes[i], identity);
        }
    } else {
        for (size_t i = 0; i < data->nodes_count; ++i) {
            if (!data->nodes[i].parent) WalkNode(ctx, &data->nodes[i], identity);
        }
    }

    out.missing_textures = ctx.missingTextures;
    const size_t dotPos = path.find_last_of(L'.');
    const bool isGlb = bytes.empty() ? (dotPos != std::wstring::npos && path.substr(dotPos + 1) == L"glb")
                                     : data->file_type == cgltf_file_type_glb;
    out.format = isGlb ? "GLB" : "glTF";
    if (out.missing_textures > 0) {
        out.note = std::to_string(out.missing_textures) + " 张贴图未找到，已按白模显示";
    }

    cgltf_free(data);
    return !out.meshes.empty();
}

}  // namespace scene3d
}  // namespace v233
