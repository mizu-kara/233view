// fbx_probe.cpp — 验证 ufbx 能否解析 FBX，并打印网格/材质信息
#include <windows.h>

#include <cstdio>
#include <string>

#include "ufbx.h"

namespace {

const char* Safe(const ufbx_string& s) { return s.data ? s.data : ""; }

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::printf("usage: fbx_probe <file.fbx>\n");
        return 1;
    }

    char utf8[MAX_PATH * 3]{};
    WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, utf8, sizeof(utf8), nullptr, nullptr);

    // ufbx 的 opts 以 _begin_zero 开头，零初始化即可（向后兼容小结构体）
    ufbx_load_opts opts = {};
    ufbx_error error = {};

    LARGE_INTEGER t0{}, t1{}, freq{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    ufbx_scene* scene = ufbx_load_file(utf8, &opts, &error);

    QueryPerformanceCounter(&t1);
    const double ms = (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;

    if (!scene) {
        std::printf("LOAD FAILED [type=%d]: %s\n", static_cast<int>(error.type),
                    Safe(error.description));
        if (error.stack_size > 0) {
            std::printf("  at line %u\n", static_cast<unsigned>(error.stack[0].source_line));
        }
        return 2;
    }

    std::printf("ok, parsed in %.2f ms\n", ms);
    std::printf("fbx version : %u\n", static_cast<unsigned>(scene->metadata.version));
    std::printf("exporter    : %s\n", Safe(scene->metadata.original_application.name));
    std::printf("up axis     : %d\n", static_cast<int>(scene->settings.axes.up));

    // 注意：ufbx 的 list 存的是指针数组（UFBX_LIST_TYPE(x, ufbx_mesh*)）
    size_t totalTris = 0;
    std::printf("meshes      : %zu\n", scene->meshes.count);
    for (size_t i = 0; i < scene->meshes.count; ++i) {
        const ufbx_mesh* m = scene->meshes.data[i];
        if (!m) continue;
        std::printf("  [%zu] '%s' verts=%zu tris=%zu uv=%d mats=%zu\n", i, Safe(m->name),
                    m->num_vertices, m->num_triangles, m->vertex_uv.exists ? 1 : 0,
                    m->materials.count);
        totalTris += m->num_triangles;
    }
    std::printf("total tris  : %zu\n", totalTris);

    std::printf("materials   : %zu\n", scene->materials.count);
    for (size_t i = 0; i < scene->materials.count; ++i) {
        const ufbx_material* mat = scene->materials.data[i];
        if (!mat) continue;
        const ufbx_material_map& d = mat->fbx.diffuse_color;
        std::printf("  [%zu] '%s'  diffuse=(%.3f %.3f %.3f)  texture=%s\n", i, Safe(mat->name),
                    d.value_vec3.x, d.value_vec3.y, d.value_vec3.z,
                    d.texture ? Safe(d.texture->relative_filename) : "(none)");
    }

    std::printf("texture files: %zu\n", scene->texture_files.count);
    for (size_t i = 0; i < scene->texture_files.count; ++i) {
        const ufbx_texture_file& tf = scene->texture_files.data[i];
        std::printf("  [%zu] '%s'\n", i, Safe(tf.filename));
    }

    ufbx_free_scene(scene);
    return 0;
}
