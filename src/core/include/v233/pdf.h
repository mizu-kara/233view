// pdf.h — PDF / AI 渲染（基于 PDFium，运行时动态加载）
//
// 设计要点：
//   * 不链接 pdfium 的导入库，而是运行时 LoadLibraryW + GetProcAddress。
//     原因：shell 扩展是 /MT、pdfium.dll 是 /MD，静态链接会把两套 CRT 拉进来；
//     而且 dllhost 加载 DLL 时不会搜索本模块所在目录，导入库会让整个 DLL 加载失败。
//   * 只走纯 C 边界（FPDF_* 都是 C ABI），跨 CRT 安全。
//   * pdfium.dll 缺失时优雅降级：返回 false，调用方回退到图标。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct v233_source;

namespace v233 {

// 指定 pdfium.dll 所在目录。shell 扩展在 dllhost 里跑，必须显式告诉它自己的目录。
void PdfSetLibraryDirectory(const std::wstring& dir);

// 加载 pdfium.dll 并初始化库。可重复调用，只在第一次真正加载。
// 失败时 error 里写入原因。
bool PdfInitialize(std::string* error = nullptr);

bool PdfIsAvailable();

struct PdfPageInfo {
    int pageCount = 0;
    double widthPt = 0;   // 1/72 英寸
    double heightPt = 0;
};

// 读取页数与首页尺寸
bool PdfGetInfo(const std::wstring& path, PdfPageInfo& info, std::string* error = nullptr);

struct PdfRender {
    bool ok = false;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> bgra;  // 不透明，白底
    int pageCount = 0;
    std::string error;
};

// 把第 pageIndex 页渲染到 targetLongest（长边像素），保持比例。
// pageIndex < 0 表示第 0 页。
PdfRender PdfRenderPage(const std::wstring& path, int pageIndex, uint32_t targetLongest);

// 同上，但输入是内存中的文件数据（shell 扩展拿到的是 IStream，不是路径）
PdfRender PdfRenderPageFromMemory(const uint8_t* data, size_t size, int pageIndex,
                                  uint32_t targetLongest);

// Borrow a seekable byte source for one synchronous thumbnail render.
PdfRender PdfRenderFromSource(const v233_source& source, uint32_t size, int pageIndex,
                              uint32_t targetLongest, int maxPages);

// 把所有页（AI 的多个画板）按网格拼成一张图，长边约 targetLongest 像素。
// maxPages 限制单次参与拼合的页数，避免超大文档把缩略图拖慢。
PdfRender PdfRenderAllPages(const std::wstring& path, uint32_t targetLongest, int maxPages = 24);

PdfRender PdfRenderAllPagesFromMemory(const uint8_t* data, size_t size, uint32_t targetLongest,
                                      int maxPages = 24);

bool PdfGetInfoFromMemory(const uint8_t* data, size_t size, PdfPageInfo& info,
                          std::string* error = nullptr);

// 探测「画板外还有内容」——AI 里放在画板之外的元素在预览里是看不到的，
// 需要提示用户（防呆）。
//
// 实现：遍历页面所有对象的包围盒，取超出页面的最大值。
// 不依赖 Illustrator，纯 PDFium 本地算完（毫秒级）。
// 返回 false 表示拿不到（pdfium 版本没有编辑 API，或文件不是 PDF 兼容格式），
// 调用方应回退到原来的 Illustrator 探测。
bool PdfContentOverflow(const uint8_t* data, size_t size, int pageIndex,
                        double& overflowPt, double& pageLongestPt);

// 判断缓冲区是否是 PDF（%PDF- 或 Adobe 的 %!PS 都不算；AI 的 PDF 兼容文件以 %PDF 开头）
bool LooksLikePdf(const uint8_t* data, size_t size);

// 内容里是否带 Illustrator 标记。用来决定"多画板拼合"还是"只显示第一页"：
// AI 导出的 PDF 里 XMP 会写 <xmp:CreatorTool>Adobe Illustrator ...，私有数据段写 AIPrivateData。
bool LooksLikeIllustrator(const uint8_t* data, size_t size);

// 判断 .ai 的 PDF 部分是不是"占位警告页"。
//
// 背景：保存时若没勾"创建 PDF 兼容文件"，Illustrator 仍会写一个合法的 PDF，
// 但页面上画的是"请在 Illustrator 里重新存储"的提示（还是转成的轮廓路径，
// 提取不到文字）。这种页绝不能拿去当缩略图。
//
// 实测判据（4 个样本可完全区分）：
//   兼容版  ：pages = 画板数，/Subtype /Form 出现 0 次
//   占位版  ：pages = 1，  /Subtype /Form ≥ 1，无 /Subtype /Image，字体数 ≥ 4
// 保守起见：只有同时满足才判为占位；判错也只是多试一次 Illustrator，
// 不会丢预览（调用方会回退到直接渲染）。
bool LooksLikeAiStub(const uint8_t* data, size_t size);

// EPS 的 %%BeginPreview 预览块解码（老式 .eps / 非 PDF 兼容的 .ai）
// 返回 ARGB 位图（不透明），失败返回 false。
bool DecodeEpsPreview(const uint8_t* data, size_t size, PdfRender& out);

}  // namespace v233
