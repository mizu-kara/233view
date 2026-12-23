// image_wic.cpp
#include "v233/image_wic.h"

#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

namespace v233 {
namespace {

using Microsoft::WRL::ComPtr;

// 进程级缓存的 WIC 工厂。
// 注意：故意不释放（进程退出时由系统回收）。若用静态 ComPtr，它会在
// CoUninitialize 之后析构并 Release，造成退出时 0xC0000005 崩溃——
// 这在 explorer.exe 里是不可接受的。
IWICImagingFactory* GetFactoryRaw() {
    static IWICImagingFactory* factory = nullptr;
    static SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    if (!factory) {
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    }
    ReleaseSRWLockExclusive(&lock);
    return factory;
}

ComPtr<IWICImagingFactory> GetFactory() {
    ComPtr<IWICImagingFactory> factory;
    IWICImagingFactory* raw = GetFactoryRaw();
    if (raw) {
        raw->AddRef();  // ComPtr 持独立引用，出作用域释放；静态缓存的那份永不释放
        factory.Attach(raw);
    }
    return factory;
}

void SetError(std::string* error, const char* text) {
    if (error) *error = text;
}

}  // namespace

bool DecodeToBgra(const uint8_t* data, size_t size, uint32_t targetW, uint32_t targetH,
                  Bitmap32& out, std::string* error, int tiffPage, int* tiffPages) {
    out = Bitmap32{};
    if (!data || size == 0) {
        SetError(error, "empty input");
        return false;
    }

    ComPtr<IWICImagingFactory> factory = GetFactory();
    if (!factory) {
        SetError(error, "WIC factory unavailable");
        return false;
    }

    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(data, static_cast<UINT>(size)));
    if (!stream) {
        SetError(error, "cannot create stream");
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                  WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) {
        SetError(error, "WIC cannot decode this stream");
        return false;
    }

    // 多帧容器选"最大的一帧"。ICO 里每帧是同一图标的不同尺寸，且按升序存——
    // 固定取 frame 0 会让缩略图只有一粒 16×16（2026-12-13 实测确认）。
    // 多页 TIFF 各页通常同尺寸，取最大页对缩略图也无害。
    UINT frameIndex = 0;
    UINT frameCount = 0;
    GUID container{};
    const bool multi = SUCCEEDED(decoder->GetFrameCount(&frameCount)) && frameCount > 1;
    if (multi && tiffPage >= 0 && SUCCEEDED(decoder->GetContainerFormat(&container)) &&
        IsEqualGUID(container, GUID_ContainerFormatTiff)) {
        if (frameCount > INT_MAX || UINT(tiffPage) >= frameCount) {
            SetError(error, "invalid TIFF page");
            return false;
        }
        if (tiffPages) *tiffPages = int(frameCount);
        frameIndex = UINT(tiffPage);
    } else if (multi) {
        ULONGLONG bestArea = 0;
        for (UINT i = 0; i < frameCount; ++i) {
            ComPtr<IWICBitmapFrameDecode> probe;
            if (FAILED(decoder->GetFrame(i, &probe)) || !probe) continue;
            UINT pw = 0, ph = 0;
            if (FAILED(probe->GetSize(&pw, &ph))) continue;
            const ULONGLONG area = static_cast<ULONGLONG>(pw) * ph;
            if (area > bestArea) {
                bestArea = area;
                frameIndex = i;
            }
        }
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(frameIndex, &frame);
    if (FAILED(hr) || !frame) {
        SetError(error, "WIC cannot read the selected frame");
        return false;
    }

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) {
        SetError(error, "WIC converter creation failed");
        return false;
    }
    hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        SetError(error, "WIC pixel format conversion failed");
        return false;
    }

    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    if (w == 0 || h == 0) {
        SetError(error, "zero sized image");
        return false;
    }

    ComPtr<IWICBitmapSource> source = converter;
    if (targetW > 0 && w > targetW) {
        const double scale = static_cast<double>(targetW) / static_cast<double>(w);
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr) && SUCCEEDED(scaler->Initialize(converter.Get(), targetW,
                                                          std::max<uint32_t>(
                                                              1, static_cast<uint32_t>(h * scale)),
                                                          WICBitmapInterpolationModeFant))) {
            source = scaler;
            w = targetW;
            h = std::max<uint32_t>(1, static_cast<uint32_t>(h * scale));
        }
    } else if (targetH > 0 && h > targetH) {
        const double scale = static_cast<double>(targetH) / static_cast<double>(h);
        const uint32_t newH = targetH;
        const uint32_t newW = std::max<uint32_t>(1, static_cast<uint32_t>(w * scale));
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr) &&
            SUCCEEDED(scaler->Initialize(converter.Get(), newW, newH,
                                         WICBitmapInterpolationModeFant))) {
            source = scaler;
            w = newW;
            h = newH;
        }
    }

    const UINT stride = w * 4;
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(stride) * h);
    hr = source->CopyPixels(nullptr, stride, static_cast<UINT>(out.pixels.size()),
                            out.pixels.data());
    if (FAILED(hr)) {
        out = Bitmap32{};
        SetError(error, "WIC CopyPixels failed");
        return false;
    }
    return true;
}

HBITMAP CreateHBitmap(const Bitmap32& bmp) {    if (!bmp.valid()) return nullptr;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = static_cast<LONG>(bmp.width);
    bi.bmiHeader.biHeight = -static_cast<LONG>(bmp.height);  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmp || !bits) {
        if (hbmp) DeleteObject(hbmp);
        return nullptr;
    }
    std::copy(bmp.pixels.begin(), bmp.pixels.end(), static_cast<uint8_t*>(bits));
    return hbmp;
}

// ---------------------------------------------------------------- 色彩转换

namespace {

inline uint8_t Clamp8(double v) {
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return static_cast<uint8_t>(v + 0.5);
}

// Lab(D50) -> sRGB。Photoshop 的 Lab 使用 D50 白点。
void LabToSrgb(double L, double a, double b, uint8_t& r, uint8_t& g, uint8_t& bl) {
    // L 0..100, a/b -128..127
    const double fy = (L + 16.0) / 116.0;
    const double fx = fy + a / 500.0;
    const double fz = fy - b / 200.0;

    auto finv = [](double t) {
        const double t3 = t * t * t;
        return (t3 > 0.008856) ? t3 : (t - 16.0 / 116.0) / 7.787;
    };

    // D50 参考白
    const double Xn = 0.9642, Yn = 1.0, Zn = 0.8249;
    const double X = Xn * finv(fx);
    const double Y = Yn * finv(fy);
    const double Z = Zn * finv(fz);

    // XYZ(D50) -> linear sRGB (Bradford 适配到 D65)
    const double Xd = X * 0.9555766 + Y * -0.0230393 + Z * 0.0631636;
    const double Yd = X * -0.0282895 + Y * 1.0099416 + Z * 0.0210077;
    const double Zd = X * 0.0122982 + Y * -0.0204830 + Z * 1.3299098;

    double rl = 3.2404542 * Xd - 1.5371385 * Yd - 0.4985314 * Zd;
    double gl = -0.9692660 * Xd + 1.8760108 * Yd + 0.0415560 * Zd;
    double bll = 0.0556434 * Xd - 0.2040259 * Yd + 1.0572252 * Zd;

    auto gamma = [](double v) {
        if (v <= 0.0031308) return 12.92 * v;
        return 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
    };

    r = Clamp8(gamma(rl) * 255.0);
    g = Clamp8(gamma(gl) * 255.0);
    bl = Clamp8(gamma(bll) * 255.0);
}

// 无 ICC 时的 CMYK -> sRGB 近似（US Web Coated SWOP 的粗近似）
inline void CmykToSrgbNaive(uint8_t c, uint8_t m, uint8_t y, uint8_t k, uint8_t& r, uint8_t& g,
                            uint8_t& b) {
    const double kk = 1.0 - k / 255.0;
    r = Clamp8((1.0 - c / 255.0) * kk * 255.0);
    g = Clamp8((1.0 - m / 255.0) * kk * 255.0);
    b = Clamp8((1.0 - y / 255.0) * kk * 255.0);
}

}  // namespace

bool ConvertToSrgb(const uint8_t* pixels, uint32_t width, uint32_t height, SrcFormat format,
                   const uint8_t* iccProfile, size_t iccSize, std::vector<uint8_t>& rgbaOut) {
    rgbaOut.clear();
    if (!pixels || width == 0 || height == 0) return false;
    if (static_cast<uint64_t>(width) * height > 400ull * 1000 * 1000) return false;

    const size_t pixelCount = static_cast<size_t>(width) * height;
    rgbaOut.resize(pixelCount * 4);

    // 1) 有 ICC 且格式需要转换 -> 走 WIC
    bool allowIcc = true;
    {
        wchar_t flag[8]{};
        if (GetEnvironmentVariableW(L"V233_NO_ICC", flag, 8) > 0) allowIcc = false;
    }
    if (allowIcc && iccProfile && iccSize > 0 &&
        (format == SrcFormat::Cmyk32 || format == SrcFormat::Rgb24)) {
        IWICImagingFactory* factory = GetFactoryRaw();
        if (factory) {
            ComPtr<IWICColorContext> srcCtx;
            ComPtr<IWICColorContext> dstCtx;
            ComPtr<IWICBitmap> bitmap;
            ComPtr<IWICFormatConverter> converter;

            // 注意：Rgb24 传进来的就是 R,G,B 顺序，必须声明成 24bppRGB，
            // 不能写成 24bppBGR —— 否则会静默把红蓝互换（G 通道却完全正确，很容易漏掉）。
            const GUID& srcGuid = (format == SrcFormat::Cmyk32) ? GUID_WICPixelFormat32bppCMYK
                                                               : GUID_WICPixelFormat24bppRGB;
            const UINT stride = width * ((format == SrcFormat::Cmyk32) ? 4 : 3);

            bool ok = SUCCEEDED(factory->CreateColorContext(&srcCtx)) &&
                      SUCCEEDED(srcCtx->InitializeFromMemory(const_cast<BYTE*>(iccProfile),
                                                             static_cast<DWORD>(iccSize))) &&
                      SUCCEEDED(factory->CreateColorContext(&dstCtx)) &&
                      SUCCEEDED(dstCtx->InitializeFromExifColorSpace(1)) &&  // 1 = sRGB
                      SUCCEEDED(factory->CreateBitmapFromMemory(
                          width, height, srcGuid, stride,
                          static_cast<UINT>(pixelCount * ((format == SrcFormat::Cmyk32) ? 4 : 3)),
                          const_cast<BYTE*>(pixels), &bitmap)) &&
                      SUCCEEDED(factory->CreateFormatConverter(&converter));

            if (ok) {
                // IWICColorTransform 是独立 coclass，需要先创建再查询
                // CLSID_WICColorTransform = {B66F034F-D0E2-40AB-B436-6DE39E321A94}
                static const CLSID kClsidColorTransform = {
                    0xb66f034f, 0xd0e2, 0x40ab, {0xb4, 0x36, 0x6d, 0xe3, 0x9e, 0x32, 0x1a, 0x94}};
                ComPtr<IWICColorTransform> transform;
                if (SUCCEEDED(CoCreateInstance(kClsidColorTransform, nullptr,
                                               CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&transform))) &&
                    SUCCEEDED(transform->Initialize(bitmap.Get(), srcCtx.Get(), dstCtx.Get(),
                                                    GUID_WICPixelFormat32bppBGRA))) {
                    std::vector<uint8_t> bgra(pixelCount * 4);
                    if (SUCCEEDED(transform->CopyPixels(nullptr, width * 4,
                                                        static_cast<UINT>(bgra.size()),
                                                        bgra.data()))) {
                        for (size_t i = 0; i < pixelCount; ++i) {
                            rgbaOut[i * 4 + 0] = bgra[i * 4 + 2];
                            rgbaOut[i * 4 + 1] = bgra[i * 4 + 1];
                            rgbaOut[i * 4 + 2] = bgra[i * 4 + 0];
                            rgbaOut[i * 4 + 3] = 255;
                        }
                        return true;
                    }
                }
            }
        }
        // 失败则落到下面的近似路径
    }

    // 2) 近似路径
    switch (format) {
        case SrcFormat::Rgb24:
            for (size_t i = 0; i < pixelCount; ++i) {
                rgbaOut[i * 4 + 0] = pixels[i * 3 + 0];
                rgbaOut[i * 4 + 1] = pixels[i * 3 + 1];
                rgbaOut[i * 4 + 2] = pixels[i * 3 + 2];
                rgbaOut[i * 4 + 3] = 255;
            }
            return true;
        case SrcFormat::Bgr24:
            for (size_t i = 0; i < pixelCount; ++i) {
                rgbaOut[i * 4 + 0] = pixels[i * 3 + 2];
                rgbaOut[i * 4 + 1] = pixels[i * 3 + 1];
                rgbaOut[i * 4 + 2] = pixels[i * 3 + 0];
                rgbaOut[i * 4 + 3] = 255;
            }
            return true;
        case SrcFormat::Gray8:
            for (size_t i = 0; i < pixelCount; ++i) {
                const uint8_t v = pixels[i];
                rgbaOut[i * 4 + 0] = v;
                rgbaOut[i * 4 + 1] = v;
                rgbaOut[i * 4 + 2] = v;
                rgbaOut[i * 4 + 3] = 255;
            }
            return true;
        case SrcFormat::Cmyk32:
            for (size_t i = 0; i < pixelCount; ++i) {
                uint8_t r, g, b;
                CmykToSrgbNaive(pixels[i * 4 + 0], pixels[i * 4 + 1], pixels[i * 4 + 2],
                                pixels[i * 4 + 3], r, g, b);
                rgbaOut[i * 4 + 0] = r;
                rgbaOut[i * 4 + 1] = g;
                rgbaOut[i * 4 + 2] = b;
                rgbaOut[i * 4 + 3] = 255;
            }
            return true;
    }
    return false;
}

bool SavePng(const uint8_t* rgba, uint32_t width, uint32_t height, const std::wstring& path) {
    if (!rgba || width == 0 || height == 0) return false;
    IWICImagingFactory* factory = GetFactoryRaw();
    if (!factory) return false;

    // 关键：WIC 的 PNG 编码器会把请求的像素格式替换成它自己支持的那个
    // （SetPixelFormat 是 in/out 参数）。实测它会把 32bppRGBA 换成 32bppBGRA，
    // 若仍按 RGBA 传字节，红蓝就会被静默互换。
    // 所以这里统一先转成 BGRA，并显式要求 32bppBGRA。
    const size_t pixelCount = static_cast<size_t>(width) * height;
    std::vector<uint8_t> bgra(pixelCount * 4);
    for (size_t i = 0; i < pixelCount; ++i) {
        bgra[i * 4 + 0] = rgba[i * 4 + 2];  // B
        bgra[i * 4 + 1] = rgba[i * 4 + 1];  // G
        bgra[i * 4 + 2] = rgba[i * 4 + 0];  // R
        bgra[i * 4 + 3] = rgba[i * 4 + 3];  // A
    }

    ComPtr<IWICBitmap> bitmap;
    if (FAILED(factory->CreateBitmapFromMemory(
            width, height, GUID_WICPixelFormat32bppBGRA, width * 4,
            static_cast<UINT>(bgra.size()), bgra.data(), &bitmap))) {
        return false;
    }

    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(&frame, &props))) return false;
    if (FAILED(frame->Initialize(props.Get()))) return false;
    if (FAILED(frame->SetSize(width, height))) return false;

    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt))) return false;
    // 编码器若又改了格式，用转换器兜住，避免再次静默串色
    if (!IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA)) {
        ComPtr<IWICFormatConverter> conv;
        if (FAILED(factory->CreateFormatConverter(&conv))) return false;
        if (FAILED(conv->Initialize(bitmap.Get(), fmt, WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom))) {
            return false;
        }
        if (FAILED(frame->WriteSource(conv.Get(), nullptr))) return false;
    } else if (FAILED(frame->WritePixels(height, width * 4, static_cast<UINT>(bgra.size()),
                                         bgra.data()))) {
        return false;
    }

    if (FAILED(frame->Commit())) return false;
    return SUCCEEDED(encoder->Commit());
}

bool ResizeRgbaToBgra(const uint8_t* rgba, uint32_t srcW, uint32_t srcH, uint32_t dstW,
                      uint32_t dstH, Bitmap32& out) {
    out = Bitmap32{};
    if (!rgba || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) return false;

    out.width = dstW;
    out.height = dstH;
    out.pixels.resize(static_cast<size_t>(dstW) * dstH * 4);

    // 双线性采样（源坐标按像素中心对齐）
    const double sxScale = static_cast<double>(srcW) / dstW;
    const double syScale = static_cast<double>(srcH) / dstH;

    for (uint32_t dy = 0; dy < dstH; ++dy) {
        const double fy = (dy + 0.5) * syScale - 0.5;
        int y0 = static_cast<int>(std::floor(fy));
        const double wy = fy - y0;
        int y1 = y0 + 1;
        y0 = std::clamp(y0, 0, static_cast<int>(srcH) - 1);
        y1 = std::clamp(y1, 0, static_cast<int>(srcH) - 1);

        for (uint32_t dx = 0; dx < dstW; ++dx) {
            const double fx = (dx + 0.5) * sxScale - 0.5;
            int x0 = static_cast<int>(std::floor(fx));
            const double wx = fx - x0;
            int x1 = x0 + 1;
            x0 = std::clamp(x0, 0, static_cast<int>(srcW) - 1);
            x1 = std::clamp(x1, 0, static_cast<int>(srcW) - 1);

            const uint8_t* p00 = rgba + (static_cast<size_t>(y0) * srcW + x0) * 4;
            const uint8_t* p10 = rgba + (static_cast<size_t>(y0) * srcW + x1) * 4;
            const uint8_t* p01 = rgba + (static_cast<size_t>(y1) * srcW + x0) * 4;
            const uint8_t* p11 = rgba + (static_cast<size_t>(y1) * srcW + x1) * 4;

            uint8_t c[4];
            for (int k = 0; k < 4; ++k) {
                const double top = p00[k] * (1.0 - wx) + p10[k] * wx;
                const double bottom = p01[k] * (1.0 - wx) + p11[k] * wx;
                const double v = top * (1.0 - wy) + bottom * wy;
                c[k] = static_cast<uint8_t>(std::clamp(v + 0.5, 0.0, 255.0));
            }

            // RGBA -> 预乘 BGRA
            const uint32_t a = c[3];
            uint8_t* dst = out.pixels.data() + (static_cast<size_t>(dy) * dstW + dx) * 4;
            dst[0] = static_cast<uint8_t>((c[2] * a + 127) / 255);
            dst[1] = static_cast<uint8_t>((c[1] * a + 127) / 255);
            dst[2] = static_cast<uint8_t>((c[0] * a + 127) / 255);
            dst[3] = static_cast<uint8_t>(a);
        }
    }
    return true;
}

}  // namespace v233
