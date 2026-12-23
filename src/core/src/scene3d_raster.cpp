// scene3d_raster.cpp — 软件光栅器
//
// 无 OpenGL：缩略图跑在 dllhost 里没有 GL 上下文，且要确定性输出。
// 管线：模型变换 → 视图 → 投影 → 视口 → z-buffer 光栅 → Lambert 着色。
#include "v233/scene3d.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace v233 {
namespace scene3d {
namespace {

constexpr float kPi = 3.14159265358979323846f;

inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// ---------------- 向量 / 矩阵 ----------------
inline Vec3 Add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Scale(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 Normalize(const Vec3& a) {
    const float len = std::sqrt(Dot(a, a));
    if (len <= 1e-8f) return {0, 1, 0};
    return Scale(a, 1.0f / len);
}

Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += a.m[k * 4 + row] * b.m[c * 4 + k];
            r.m[c * 4 + row] = sum;
        }
    }
    return r;
}

// 变换一个点（w=1），返回齐次坐标
void TransformPoint(const Mat4& m, const Vec3& p, float out[4]) {
    out[0] = m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12];
    out[1] = m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13];
    out[2] = m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14];
    out[3] = m.m[3] * p.x + m.m[7] * p.y + m.m[11] * p.z + m.m[15];
}

// 变换一个方向（w=0），用于法线（只支持刚体+等比缩放）
void TransformDir(const Mat4& m, const Vec3& d, Vec3& out) {
    out.x = m.m[0] * d.x + m.m[4] * d.y + m.m[8] * d.z;
    out.y = m.m[1] * d.x + m.m[5] * d.y + m.m[9] * d.z;
    out.z = m.m[2] * d.x + m.m[6] * d.y + m.m[10] * d.z;
}

Mat4 LookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
    const Vec3 f = Normalize(Sub(target, eye));
    const Vec3 s = Normalize(Cross(f, up));
    const Vec3 u = Cross(s, f);
    Mat4 m;
    m.m[0] = s.x; m.m[4] = s.y; m.m[8] = s.z;   m.m[12] = -Dot(s, eye);
    m.m[1] = u.x; m.m[5] = u.y; m.m[9] = u.z;   m.m[13] = -Dot(u, eye);
    m.m[2] = -f.x; m.m[6] = -f.y; m.m[10] = -f.z; m.m[14] = Dot(f, eye);
    m.m[3] = 0; m.m[7] = 0; m.m[11] = 0; m.m[15] = 1;
    return m;
}

Mat4 Perspective(float fov_deg, float aspect, float zn, float zf) {
    const float f = 1.0f / std::tan(fov_deg * kPi / 360.0f);
    Mat4 m;
    std::memset(m.m, 0, sizeof(m.m));
    m.m[0] = f / (aspect > 1e-6f ? aspect : 1.0f);
    m.m[5] = f;
    m.m[10] = (zf + zn) / (zn - zf);
    m.m[11] = -1.0f;
    m.m[14] = (2.0f * zf * zn) / (zn - zf);
    return m;
}

Vec3 EyeFromCamera(const Camera& cam) {
    const float cp = std::cos(cam.pitch), sp = std::sin(cam.pitch);
    const float cy = std::cos(cam.yaw), sy = std::sin(cam.yaw);
    return Add(cam.target,
               Vec3{cam.distance * cp * sy, cam.distance * sp, cam.distance * cp * cy});
}

// 双线性采样（越界 clamp）
void SampleTexture(const Material& mat, float u, float v, float out_rgb[3]) {
    if (!mat.has_texture()) {
        // 没有贴图就是「白模」：统一用中性白，靠光照表现形状。
        // 需求方定的策略——同文件夹里找不到贴图时不要用材质色（很多 FBX
        // 的 baseColor 是暗灰或脏色，渲染出来一片糊），白模最清楚。
        out_rgb[0] = 1.0f;
        out_rgb[1] = 1.0f;
        out_rgb[2] = 1.0f;
        return;
    }
    // 环绕
    u = u - std::floor(u);
    v = v - std::floor(v);
    const float fx = u * (mat.tex_w - 1);
    const float fy = (1.0f - v) * (mat.tex_h - 1);  // 图像 v 向下
    const int x0 = int(fx), y0 = int(fy);
    const int x1 = std::min(x0 + 1, mat.tex_w - 1);
    const int y1 = std::min(y0 + 1, mat.tex_h - 1);
    const float tx = fx - x0, ty = fy - y0;

    auto texel = [&](int x, int y, float c[3]) {
        const uint8_t* p = &mat.tex_bgra[(size_t(y) * mat.tex_w + x) * 4];
        c[0] = p[2] / 255.0f;  // B G R A → rgb
        c[1] = p[1] / 255.0f;
        c[2] = p[0] / 255.0f;
    };
    float c00[3], c10[3], c01[3], c11[3];
    texel(x0, y0, c00);
    texel(x1, y0, c10);
    texel(x0, y1, c01);
    texel(x1, y1, c11);
    for (int i = 0; i < 3; ++i) {
        const float a = c00[i] + (c10[i] - c00[i]) * tx;
        const float b = c01[i] + (c11[i] - c01[i]) * tx;
        out_rgb[i] = a + (b - a) * ty;
    }
}

struct VertexOut {
    float x = 0, y = 0;       // 屏幕像素坐标
    float inv_w = 0;          // 1/w，用于透视校正插值
    float z = 0;              // 深度（0..1，越小越近）
    Vec3 normal;              // 世界空间
    float u = 0, v = 0;
};

}  // namespace

// ---------------------------------------------------------------- Aabb
void Aabb::extend(const Vec3& p) {
    if (!valid) {
        min = max = p;
        valid = true;
        return;
    }
    min.x = std::min(min.x, p.x);
    min.y = std::min(min.y, p.y);
    min.z = std::min(min.z, p.z);
    max.x = std::max(max.x, p.x);
    max.y = std::max(max.y, p.y);
    max.z = std::max(max.z, p.z);
}

Vec3 Aabb::center() const {
    return {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f};
}

float Aabb::radius() const {
    if (!valid) return 1.0f;
    const Vec3 d = Sub(max, min);
    const float r = 0.5f * std::sqrt(Dot(d, d));
    return r > 1e-4f ? r : 1.0f;
}

// ---------------------------------------------------------------- Scene
void Scene::clear() {
    meshes.clear();
    materials.clear();
    bounds = Aabb{};
    triangle_count = 0;
    format.clear();
    note.clear();
    referenceMesh = false;
    missing_textures = 0;
    material_count = 0;
}

// ---------------------------------------------------------------- Frame
void FrameScene(const Scene& scene, Camera& cam, float aspect) {
    if (!scene.bounds.valid) return;
    cam.target = scene.bounds.center();
    const float r = scene.bounds.radius();
    // 让包围球刚好填满视野：distance = r / sin(fov/2)，再留 12% 边距
    const float half = cam.fov_deg * kPi / 360.0f;
    const float fit_v = r / std::max(0.05f, std::sin(half));
    // 竖向视角固定，横向窄时按 aspect 加距离
    const float fit = (aspect < 1.0f) ? fit_v / std::max(0.2f, aspect) : fit_v;
    cam.distance = fit * 1.12f;
}

// ---------------------------------------------------------------- Render
bool Render(const Scene& scene, const Camera& cam_in, const RenderOptions& opt,
            std::vector<uint8_t>& out_bgra, std::string* error) {
    if (opt.width == 0 || opt.height == 0) {
        if (error) *error = "output size is zero";
        return false;
    }
    if (scene.empty()) {
        if (error) *error = "scene is empty";
        return false;
    }

    Camera cam = cam_in;
    if (cam.distance <= 1e-4f) FrameScene(scene, cam, float(opt.width) / float(opt.height));

    const int W = int(opt.width), H = int(opt.height);
    out_bgra.assign(size_t(W) * H * 4, 0);
    if (opt.bg_rgba) {
        for (size_t i = 0; i < size_t(W) * H; ++i) {
            out_bgra[i * 4 + 0] = opt.bg_rgba[2];
            out_bgra[i * 4 + 1] = opt.bg_rgba[1];
            out_bgra[i * 4 + 2] = opt.bg_rgba[0];
            out_bgra[i * 4 + 3] = opt.bg_rgba[3];
        }
    }

    const Vec3 eye = EyeFromCamera(cam);
    const Mat4 view = LookAt(eye, cam.target, Vec3{0, 1, 0});
    const float aspect = float(W) / float(H);
    const float r = scene.bounds.radius();
    const Mat4 proj = Perspective(cam.fov_deg, aspect, std::max(r * 0.01f, 0.01f),
                                  std::max(r * 20.0f, 10.0f));
    const Mat4 viewProj = Mul(proj, view);

    // 深度缓冲（越大越远）
    std::vector<float> depth(size_t(W) * H, 1e30f);

    // 光照预算：白模要「亮处接近纯白、暗处明显灰」才有立体感。
    // 总增益必须压到 1.0 出头，否则整片过曝糊成一个白块（实测 1.76 就是这样）。
    const Vec3 lightDir[2] = {Normalize(Vec3{0.42f, 0.82f, 0.52f}),
                              Normalize(Vec3{-0.62f, 0.28f, -0.42f})};
    const float lightInt[2] = {0.18f, 0.06f};

    const Vec3 viewDirCam = Normalize(Sub(cam.target, eye));

    for (const Mesh& mesh : scene.meshes) {
        if (mesh.indices.empty() || mesh.positions.empty()) continue;
        const Material* mat = (mesh.material >= 0 && mesh.material < int(scene.materials.size()))
                                  ? &scene.materials[size_t(mesh.material)]
                                  : nullptr;
        const Material fallback;  // 浅灰默认材质
        const Material& m = mat ? *mat : fallback;

        const bool hasNormals = mesh.normals.size() == mesh.positions.size();
        const bool hasUv = mesh.uvs.size() / 2 == mesh.vertex_count();

        const size_t vcount = mesh.vertex_count();
        std::vector<VertexOut> verts(vcount);
        bool anyVisible = false;

        for (size_t i = 0; i < vcount; ++i) {
            const Vec3 p{mesh.positions[i * 3], mesh.positions[i * 3 + 1], mesh.positions[i * 3 + 2]};
            Vec3 wp;
            {
                float hp[4];
                TransformPoint(mesh.transform, p, hp);
                wp = Vec3{hp[0], hp[1], hp[2]};
            }
            float clip[4];
            TransformPoint(viewProj, wp, clip);
            VertexOut& vo = verts[i];
            if (clip[3] <= 1e-6f) {
                vo.inv_w = 0;  // 标记为不可见
                continue;
            }
            const float invW = 1.0f / clip[3];
            vo.inv_w = invW;
            const float ndcX = clip[0] * invW;
            const float ndcY = clip[1] * invW;
            const float ndcZ = clip[2] * invW;
            vo.x = (ndcX * 0.5f + 0.5f) * W;
            vo.y = (1.0f - (ndcY * 0.5f + 0.5f)) * H;
            vo.z = ndcZ * 0.5f + 0.5f;

            Vec3 n{0, 1, 0};
            if (hasNormals) {
                Vec3 ln{mesh.normals[i * 3], mesh.normals[i * 3 + 1], mesh.normals[i * 3 + 2]};
                TransformDir(mesh.transform, ln, n);
            }
            vo.normal = Normalize(n);
            if (hasUv) {
                vo.u = mesh.uvs[i * 2];
                vo.v = mesh.uvs[i * 2 + 1];
            }
            anyVisible = true;
        }
        if (!anyVisible) continue;

        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const uint32_t i0 = mesh.indices[t], i1 = mesh.indices[t + 1], i2 = mesh.indices[t + 2];
            if (i0 >= vcount || i1 >= vcount || i2 >= vcount) continue;
            const VertexOut& a = verts[i0];
            const VertexOut& b = verts[i1];
            const VertexOut& c = verts[i2];
            if (a.inv_w <= 0 || b.inv_w <= 0 || c.inv_w <= 0) continue;

            const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            if (std::fabs(area) < 1e-7f) continue;  // 退化三角形

            int minX = int(std::floor(std::min({a.x, b.x, c.x})));
            int maxX = int(std::ceil(std::max({a.x, b.x, c.x})));
            int minY = int(std::floor(std::min({a.y, b.y, c.y})));
            int maxY = int(std::ceil(std::max({a.y, b.y, c.y})));
            minX = std::max(minX, 0);
            minY = std::max(minY, 0);
            maxX = std::min(maxX, W - 1);
            maxY = std::min(maxY, H - 1);
            if (minX > maxX || minY > maxY) continue;

            const float invArea = 1.0f / area;
            for (int y = minY; y <= maxY; ++y) {
                for (int x = minX; x <= maxX; ++x) {
                    const float px = x + 0.5f, py = y + 0.5f;
                    // 重心坐标（屏幕空间）
                    float w0 = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) * invArea;
                    float w1 = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) * invArea;
                    float w2 = 1.0f - w0 - w1;
                    if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;

                    // 透视校正：按 1/w 加权
                    const float p0 = w0 * a.inv_w, p1 = w1 * b.inv_w, p2 = w2 * c.inv_w;
                    const float sum = p0 + p1 + p2;
                    if (sum <= 1e-9f) continue;
                    const float z = (p0 * a.z + p1 * b.z + p2 * c.z) / sum;

                    const size_t di = size_t(y) * W + x;
                    if (z >= depth[di]) continue;
                    depth[di] = z;

                    const float n0 = p0 / sum, n1 = p1 / sum, n2 = p2 / sum;

                    // 法线（透视校正后插值）
                    Vec3 n = Normalize(Vec3{n0 * a.normal.x + n1 * b.normal.x + n2 * c.normal.x,
                                            n0 * a.normal.y + n1 * b.normal.y + n2 * c.normal.y,
                                            n0 * a.normal.z + n1 * b.normal.z + n2 * c.normal.z});

                    float u = 0, v = 0;
                    if (hasUv) {
                        u = n0 * a.u + n1 * b.u + n2 * c.u;
                        v = n0 * a.v + n1 * b.v + n2 * c.v;
                    }
                    float base[3];
                    if (opt.shade == ShadeMode::Clay) {
                        // 白模：忽略贴图，统一中性白，只靠光照表现造型
                        base[0] = base[1] = base[2] = 1.0f;
                    } else if (opt.shade == ShadeMode::Wireframe) {
                        // 网格：面用很浅的灰做底，边另外画（见本三角形循环末尾）
                        base[0] = base[1] = base[2] = 0.93f;
                    } else {
                        SampleTexture(m, u, v, base);
                    }

                    // 白模用半球光照：法线朝上偏亮、朝下偏暗，过渡柔和，
                    // 不像纯方向光那样在低模上出斑。方向光取绝对值（双面），
                    // 模型有翻转面时也不会出现死黑。
                    const float hemi = 0.38f + 0.32f * (0.5f + 0.5f * n.y);  // 0.38..0.70
                    float lit = hemi;
                    for (int li = 0; li < 2; ++li) {
                        const float ndl = std::fabs(Dot(n, lightDir[li]));
                        lit += ndl * lightInt[li];
                    }
                    // 轻微边缘提亮，让轮廓更清楚
                    const float rim = std::pow(1.0f - Clamp01(std::fabs(Dot(n, viewDirCam))), 2.0f);
                    lit += rim * 0.06f;

                    const float alpha = m.base_color[3];
                    uint8_t* dst = &out_bgra[di * 4];
                    auto mix = [&](int ch, float lin) {
                        const float s = Clamp01(lin) * 255.0f;
                        const float oldv = dst[ch];
                        dst[ch] = uint8_t(Clamp01((oldv + (s - oldv) * alpha) / 255.0f) * 255.0f);
                    };
                    mix(2, base[0] * lit);  // R → BGRA 的 index 2
                    mix(1, base[1] * lit);  // G
                    mix(0, base[2] * lit);  // B
                    if (opt.bg_rgba) {
                        dst[3] = 255;
                    } else {
                        dst[3] = uint8_t(Clamp01(alpha + dst[3] / 255.0f * (1.0f - alpha)) * 255.0f);
                    }
                }
            }

            // 网格模式：三角形填完后再描三条边。
            // 不做深度测试（线框本来就该看到背后的结构），但线宽按分辨率放大，
            // 否则 96px 缩略图里只剩糊成一团的灰。
            if (opt.shade == ShadeMode::Wireframe) {
                const int thickness = (W >= 700) ? 2 : 1;
                const float lineVal = 0.30f;  // 深灰
                auto put = [&](int x, int y) {
                    if (x < 0 || y < 0 || x >= W || y >= H) return;
                    uint8_t* px = &out_bgra[(size_t(y) * W + x) * 4];
                    const uint8_t v = uint8_t(Clamp01(lineVal) * 255.0f);
                    px[0] = v; px[1] = v; px[2] = v; px[3] = 255;
                };
                auto drawEdge = [&](const VertexOut& p, const VertexOut& q) {
                    float x0 = p.x, y0 = p.y, x1 = q.x, y1 = q.y;
                    const float dx = x1 - x0, dy = y1 - y0;
                    const int steps = int(std::max(std::fabs(dx), std::fabs(dy)));
                    if (steps <= 0 || steps > 4000) return;
                    const float sx = dx / float(steps), sy = dy / float(steps);
                    for (int i = 0; i <= steps; ++i) {
                        const int px = int(x0 + 0.5f), py = int(y0 + 0.5f);
                        for (int ox = 0; ox < thickness; ++ox)
                            for (int oy = 0; oy < thickness; ++oy) put(px + ox, py + oy);
                        x0 += sx;
                        y0 += sy;
                    }
                };
                drawEdge(a, b);
                drawEdge(b, c);
                drawEdge(c, a);
            }
        }
    }
    return true;
}

bool RenderFile(const wchar_t* path, const Camera* cam_or_null, const RenderOptions& opt,
                std::vector<uint8_t>& out_bgra, Scene* scene_out, std::string* error) {
    Scene local;
    Scene& scene = scene_out ? *scene_out : local;
    if (!LoadScene(path, scene, error)) return false;
    Camera cam = cam_or_null ? *cam_or_null : Camera{};
    const float aspect = opt.height ? float(opt.width) / float(opt.height) : 1.0f;
    FrameScene(scene, cam, aspect);
    return Render(scene, cam, opt, out_bgra, error);
}

namespace {

// 通用：整体左乘一个旋转矩阵并重算包围盒
void ApplyRotation(Scene& scene, const Mat4& r) {
    for (Mesh& mesh : scene.meshes) {
        Mat4 outM;
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float acc = 0;
                for (int k = 0; k < 4; ++k) acc += r.m[k * 4 + row] * mesh.transform.m[col * 4 + k];
                outM.m[col * 4 + row] = acc;
            }
        }
        mesh.transform = outM;
    }
    Aabb nb;
    for (const Mesh& mesh : scene.meshes) {
        const size_t vcount = mesh.vertex_count();
        for (size_t v = 0; v < vcount; ++v) {
            const float x = mesh.positions[v * 3];
            const float y = mesh.positions[v * 3 + 1];
            const float z = mesh.positions[v * 3 + 2];
            const float wx = mesh.transform.m[0] * x + mesh.transform.m[4] * y +
                             mesh.transform.m[8] * z + mesh.transform.m[12];
            const float wy = mesh.transform.m[1] * x + mesh.transform.m[5] * y +
                             mesh.transform.m[9] * z + mesh.transform.m[13];
            const float wz = mesh.transform.m[2] * x + mesh.transform.m[6] * y +
                             mesh.transform.m[10] * z + mesh.transform.m[14];
            nb.extend(Vec3{wx, wy, wz});
        }
    }
    scene.bounds = nb;
}

}  // namespace

void RotateX(Scene& scene, float degrees) {
    const float rad = degrees * kPi / 180.0f;
    const float c = std::cos(rad), s = std::sin(rad);
    Mat4 r;
    r.m[5] = c;  r.m[9] = -s;
    r.m[6] = s;  r.m[10] = c;
    ApplyRotation(scene, r);
}

void RotateY(Scene& scene, float degrees) {
    const float rad = degrees * kPi / 180.0f;
    const float c = std::cos(rad), s = std::sin(rad);
    Mat4 r;
    r.m[0] = c;   r.m[8] = s;
    r.m[2] = -s;  r.m[10] = c;
    ApplyRotation(scene, r);
}

void RotateZ(Scene& scene, float degrees) {
    const float rad = degrees * kPi / 180.0f;
    const float c = std::cos(rad), s = std::sin(rad);
    Mat4 r;
    r.m[0] = c;  r.m[4] = -s;
    r.m[1] = s;  r.m[5] = c;
    ApplyRotation(scene, r);
}

}  // namespace scene3d
}  // namespace v233
