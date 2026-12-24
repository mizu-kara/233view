// decoder_registry.h — 宿主侧：扫描、加载、选择解码器插件
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "v233_decoder.h"

namespace v233 {
namespace plugin {

struct LoadedDecoder {
    const v233_decoder_v1* api = nullptr;
    void* module = nullptr;      // HMODULE
    std::wstring path;
};

// 扫描 decoderDir 下的 *.dll，按 ABI 校验后加载。
// 单个插件加载失败不影响其它插件（记录到日志列表）。
// 可重复调用；第二次直接返回缓存。
void Initialize(const std::wstring& decoderDir);

// 已成功加载的解码器
const std::vector<LoadedDecoder>& All();

// 加载失败的插件及原因（供 tools 打印，正式运行不用）
const std::vector<std::wstring>& Failures();

// 返回稳定的位图格式名；空串表示未知，仍需探测插件。
const char* NativeBitmapFormat(const uint8_t* data, size_t size);

// 按文件头选最匹配的解码器。没匹配返回 nullptr。
const v233_decoder_v1* PickFor(const uint8_t* head, size_t n);

// 打开文件时内容优先：原生位图魔数直接交给 WIC/Qt，强内容探针可修正错误后缀，
// 扩展名只作 OBJ/STL 等弱探针格式的回退。角标显示由宿主单独按后缀决定。
const v233_decoder_v1* PickForPath(const wchar_t* path, const uint8_t* head, size_t n);

// 把所有插件的扩展名汇总成 ".psd;.psb;..." 形式（供注册脚本使用）
std::wstring AllExtensions();

// 宿主侧的分配器实现（插件通过 v233_request 回调使用）
void* HostAlloc(void* user, size_t bytes);
void HostFree(void* user, void* p);

// 组装一个 request 的公共部分（path/head/app_dir/alloc）
struct InvokeContext {
    std::wstring path;          // 可为空
    const uint8_t* head = nullptr;
    size_t headSize = 0;
    uint64_t fileSize = 0;
    std::wstring appDir;
    int32_t page = 0;
    uint32_t targetLongest = 0;
    const v233_source* source = nullptr;  // borrowed for Invoke only
};

v233_result Invoke(const v233_decoder_v1* decoder, const InvokeContext& ctx);

// 释放 Invoke 返回的 image.pixels
void Release(v233_result& result);

}  // namespace plugin
}  // namespace v233
