// scene3d.h — 3D 场景的统一中间表示与软件光栅器（V2.0）
//
// 设计见 docs/16-3D预览设计.md。三层：
//   格式适配器（FBX / glTF / OBJ / STL）──► Scene ──► 软件光栅器 ──► BGRA8
//
// 为什么软件光栅：缩略图跑在 dllhost.exe 里没有 GL 上下文；且软件输出确定性，
// 缩略图与看图器里长得一模一样（沿用路线图决策 D6）。
//
// 这个头文件不依赖 Qt —— core 要编 /MT（shell 扩展）和 /MD（看图器）两份。
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace v233 {
namespace scene3d {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

struct Mat4 {
    // 列主序（与 OpenGL 习惯一致），m[col*4 + row]
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct Aabb {
    Vec3 min{0, 0, 0};
    Vec3 max{0, 0, 0};
    bool valid = false;
    void extend(const Vec3& p);
    float radius() const;
    Vec3 center() const;
};

struct Material {
    // 线性空间的基色（贴图会覆盖）
    float base_color[4] = {0.78f, 0.78f, 0.80f, 1.0f};
    // BGRA8 贴图；tex_w/tex_h 为 0 表示没有贴图
    std::vector<uint8_t> tex_bgra;
    int tex_w = 0;
    int tex_h = 0;
    bool has_texture() const { return tex_w > 0 && tex_h > 0 && !tex_bgra.empty(); }
};

struct Mesh {
    std::vector<float> positions;   // 3 floats / vertex
    std::vector<float> normals;     // 3 floats / vertex（可空）
    std::vector<float> uvs;         // 2 floats / vertex（可空）
    std::vector<uint32_t> indices;  // 三角形列表
    int material = -1;
    Mat4 transform;

    size_t vertex_count() const { return positions.size() / 3; }
    size_t triangle_count() const { return indices.size() / 3; }
};

struct Scene {
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    Aabb bounds;
    uint32_t triangle_count = 0;

    // 元信息，直接进状态栏
    std::string format;          // "FBX" / "GLTF" / "OBJ" / "STL"
    bool referenceMesh = false;  // Animation-only FBX using a sibling model
    std::string note;            // 缺贴图等提示（UTF-8）
    int missing_textures = 0;
    int material_count = 0;

    void clear();
    bool empty() const { return meshes.empty() || triangle_count == 0; }
};

struct Camera {
    float yaw = 0.7f;       // 弧度，绕 Y
    float pitch = 0.45f;    // 弧度，抬头为正
    float distance = 0;     // 0 = 未初始化，由 FrameScene 填
    Vec3 target{0, 0, 0};
    float fov_deg = 32.0f;
};

// 着色模式（看图器左下角那个按钮循环切换）
enum class ShadeMode {
    Material = 0,   // 有贴图用贴图；没有贴图则白模
    Clay = 1,       // 一律白模（忽略贴图），只看造型
    Wireframe = 2,  // 浅色面 + 深色边，看网格结构
};

struct RenderOptions {
    uint32_t width = 0;
    uint32_t height = 0;
    // 背景 RGBA（0-255）；nullptr 表示透明背景
    const uint8_t* bg_rgba = nullptr;
    ShadeMode shade = ShadeMode::Material;
};

// ---- 加载（按扩展名分派；找不到对应解析器返回 false）----
bool LoadScene(const wchar_t* path, Scene& out, std::string* error);

// Shell 匿名流仅允许自包含模型。ext 为小写扩展名，禁止从模型访问外部文件。
bool LoadSceneFromMemory(std::span<const uint8_t> bytes, const std::string& ext, Scene& out);

// ---- 渲染 ----
// out_bgra：width*height*4，BGRA 顺序、**非预乘**
bool Render(const Scene& scene, const Camera& cam, const RenderOptions& opt,
            std::vector<uint8_t>& out_bgra, std::string* error);

// 根据 bounds 填 target / distance（aspect = width / height）
void FrameScene(const Scene& scene, Camera& cam, float aspect);

// 便捷：加载 + 自动取景 + 渲染。缩略图与看图器共用。
bool RenderFile(const wchar_t* path, const Camera* cam_or_null, const RenderOptions& opt,
                std::vector<uint8_t>& out_bgra, Scene* scene_out, std::string* error);

// 该扩展名（小写、无点）是否属于 3D
bool Is3DExtension(const std::string& ext);

// 整体绕 X 轴旋转（度），并重算包围盒。
// 用途：FBX 的坐标轴声明不可靠——有些文件声明 Y-up 但数据是 Z-up
// （Blender 导出即如此），自动判断会误伤地板/墙面这类本来就扁的模型，
// 所以提供手动纠正（看图器里按 X 键循环 0/90/180/270）。
void RotateX(Scene& scene, float degrees);
void RotateY(Scene& scene, float degrees);
void RotateZ(Scene& scene, float degrees);

// 面数上限（超出降级，防止拖垮资源管理器）
constexpr uint32_t kMaxTriangles = 3000000;

}  // namespace scene3d
}  // namespace v233
