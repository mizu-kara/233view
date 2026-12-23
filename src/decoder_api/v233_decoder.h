// v233_decoder.h — 解码器插件与主程序之间唯一的契约
//
// 三条铁律：
//   1. 插件**只能** include 这个头，不得依赖 core 的内部头 → 保证 ABI 稳定
//   2. 内存一律走宿主提供的分配器，绝不跨模块 free（不同模块可能用不同 CRT）
//   3. 任何失败都通过 v233_status 返回，不抛异常、不崩
//
// 版本策略：abi_version 不匹配就拒绝加载，不试图兼容。
#pragma once

#include <stddef.h>
#include <stdint.h>

#define V233_DECODER_ABI 1u

// 插件必须导出的函数名
#define V233_ENTRY_EXPORT "v233_decoder_entry"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum v233_status {
    V233_OK = 0,
    V233_ERR_UNSUPPORTED = 1,   // 这个文件我不认
    V233_ERR_IO = 2,            // 读不到文件
    V233_ERR_FORMAT = 3,        // 认出来但解析失败（损坏/截断）
    V233_ERR_TOO_LARGE = 4,     // 超出安全限额
    V233_ERR_OOM = 5,
    V233_ERR_INTERNAL = 6,
    V233_ERR_UNAVAILABLE = 7,   // 依赖缺失（pdfium.dll / Illustrator / helper）
    V233_ERR_NEED_MORE = 8,     // 需要完整文件数据，宿主应重试（见 v233_request.mode）
} v233_status;

// 像素格式：BGRA8，**alpha 已预乘**（PBGRA）。
// 这样缩略图可以直接 CreateDIBSection、看图器可以直接 QImage::Format_ARGB32_Premultiplied，
// 两边都不用再做一次转换。
typedef struct v233_image {
    uint32_t width;
    uint32_t height;
    uint32_t stride;    // 每行字节数 = width * 4
    uint8_t* pixels;    // 由 req->alloc 分配，宿主负责释放
} v233_image;

// 请求
typedef struct v233_request {
    // 文件路径。宿主走 IStream 时可能为 NULL，此时只能依赖 head。
    const wchar_t* path;

    // 文件头部数据（至少 8MB，若文件更小则为完整内容）。
    // 解析头部/内嵌缩略图用这个就够了。
    const uint8_t* head;
    size_t head_size;

    // 完整文件大小；0 表示未知
    uint64_t file_size;

    // 页号：
    //   >= 0  指定页
    //   -1    全部页拼合（多画板 AI 的总览）
    int32_t page;

    // 目标长边像素。0 = 原始分辨率。
    // 缩略图会传 Explorer 请求的 cx；看图器传 0 或一个上限。
    uint32_t target_longest;

    // 宿主程序目录（插件用来找兄弟 helper，如 233Render.exe）
    const wchar_t* app_dir;

    // 内存分配器（宿主提供，插件必须用它分配 pixels）
    void* alloc_user;
    void* (*alloc)(void* user, size_t bytes);
    void (*free)(void* user, void* ptr);
} v233_request;

// 结果
typedef struct v233_result {
    v233_status status;
    v233_image image;

    // 元信息（UTF-8，宿主直接显示到状态栏）
    int32_t page_count;              // 总页数，1 = 单页
    int32_t page_index;              // 实际渲染的页；-1 表示拼合总览
    int32_t is_artboard_overview;    // 1 = 多画板拼合

    char format[16];                 // "PSD" / "AI" / "SVG"
    char color_mode[24];             // "RGB" / "CMYK" / "Gray"
    int32_t bit_depth;
    int32_t layer_count;

    char note[256];                  // 状态栏补充说明（可为空）
    char error[256];                 // 失败原因（UTF-8）
} v233_result;

// Optional synchronous range reader. A nonzero result means all bytes were read.
// Valid only for this decode call. File length comes from v233_request.file_size.
typedef struct v233_source {
    void* user;
    int (*read_at)(void* user, uint64_t offset, uint8_t* dest, uint32_t bytes);
} v233_source;

// 解码器虚表。整个结构在插件里是静态常量，生命周期 = 模块生命周期。
typedef struct v233_decoder_v1 {
    uint32_t abi_version;      // 必须 == V233_DECODER_ABI
    uint32_t struct_size;      // sizeof(v233_decoder_v1)，用于将来加字段

    const char* id;            // "psd" "pdf" "svg"
    const char* display_name;  // "Photoshop 文档"
    const char* extensions;    // "psd;psb"，分号分隔，小写无点

    // 头部嗅探，返回 0..100 的置信度。0 = 不认。
    // 宿主取所有插件里分数最高的；同分按加载顺序。
    int32_t (*probe)(const uint8_t* head, size_t n);

    // 解码。成功时 out->image.pixels 已由 req->alloc 分配。
    v233_status (*decode)(const v233_request* req, v233_result* out);

    // Optional ABI v1 tail. Hosts must check struct_size before reading this field.
    v233_status (*decode_stream)(const v233_request*, const v233_source*, v233_result*);
} v233_decoder_v1;

typedef const v233_decoder_v1* (*v233_entry_fn)(void);

#ifdef __cplusplus
}  // extern "C"
#endif
