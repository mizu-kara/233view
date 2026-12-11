// ai_convert.h — 把"未含 PDF 兼容数据"的 .ai 用 Illustrator 转成兼容副本（带缓存）
#pragma once

#include <string>

namespace v233 {

// 缓存文件路径（%LOCALAPPDATA%\233View\ai\<hash>.ai），hash 取自 路径+大小+修改时间。
std::wstring AiCachePathFor(const std::wstring& sourcePath);

// 边界探测结果的缓存路径（同目录 <hash>.bounds）。不存在表示还没探测过。
std::wstring AiBoundsCachePathFor(const std::wstring& sourcePath);

// 确保存在转换后的副本。已缓存则直接返回；否则调用 helperDir\233Render.exe 让 Illustrator 转换。
// timeoutMs 是等待上限。成功时 outConverted 为可用的 .ai 路径。
bool AiEnsureConverted(const std::wstring& sourcePath, const std::wstring& helperDir,
                       int timeoutMs, std::wstring& outConverted, std::string* error);

// 读取已缓存的边界探测结果（调用方负责在缺失时自己去跑 233Render --ai-bounds）。
// 成功时 overflowPt 为内容超出画板的最大距离（点）；<=0 表示没有超出。
bool AiReadCachedOverflow(const std::wstring& sourcePath, double& overflowPt,
                          double& artboardLongestPt);

}  // namespace v233
