// png_probe.cpp — 逐步骤复现 SavePng，打印每一步的 HRESULT
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

#include <cstdio>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    const std::wstring out = (argc > 1) ? argv[1] : L"F:\\jiujiview\\out\\_pngprobe.png";
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    const uint32_t w = 64, h = 32;
    std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4, 0x80);

    // 先确认这个进程本身能不能建文件（区分沙箱限制 vs WIC 问题）
    {
        HANDLE f = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        std::printf("CreateFileW     %s (err=%lu)\n", f == INVALID_HANDLE_VALUE ? "FAIL" : "OK",
                    f == INVALID_HANDLE_VALUE ? GetLastError() : 0UL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(f, bgra.data(), 16, &wr, nullptr);
            CloseHandle(f);
            DeleteFileW(out.c_str());
        }
    }

    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    std::printf("factory         0x%08lX\n", static_cast<unsigned long>(hr));
    if (FAILED(hr)) return 1;

    IWICBitmap* bitmap = nullptr;
    hr = factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA, w * 4,
                                         static_cast<UINT>(bgra.size()), bgra.data(), &bitmap);
    std::printf("CreateBitmap    0x%08lX\n", static_cast<unsigned long>(hr));

    IWICStream* stream = nullptr;
    hr = factory->CreateStream(&stream);
    std::printf("CreateStream    0x%08lX\n", static_cast<unsigned long>(hr));
    if (SUCCEEDED(hr)) {
        hr = stream->InitializeFromFilename(out.c_str(), GENERIC_WRITE);
        std::printf("InitFromFilename 0x%08lX\n", static_cast<unsigned long>(hr));
    }

    IWICBitmapEncoder* encoder = nullptr;
    if (SUCCEEDED(hr)) {
        hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
        std::printf("CreateEncoder   0x%08lX\n", static_cast<unsigned long>(hr));
    }
    if (SUCCEEDED(hr)) {
        hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
        std::printf("EncoderInit     0x%08lX\n", static_cast<unsigned long>(hr));
    }

    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    if (SUCCEEDED(hr)) {
        hr = encoder->CreateNewFrame(&frame, &props);
        std::printf("CreateNewFrame  0x%08lX  props=%p\n", static_cast<unsigned long>(hr),
                    static_cast<void*>(props));
    }
    if (SUCCEEDED(hr)) {
        hr = frame->Initialize(props);
        std::printf("FrameInit       0x%08lX\n", static_cast<unsigned long>(hr));
    }
    if (SUCCEEDED(hr)) {
        hr = frame->SetSize(w, h);
        std::printf("SetSize         0x%08lX\n", static_cast<unsigned long>(hr));
    }
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr)) {
        hr = frame->SetPixelFormat(&fmt);
        const bool same = IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA);
        std::printf("SetPixelFormat  0x%08lX  sameAsBGRA=%d\n", static_cast<unsigned long>(hr),
                    same ? 1 : 0);
    }
    if (SUCCEEDED(hr) && IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA)) {
        hr = frame->WritePixels(h, w * 4, static_cast<UINT>(bgra.size()), bgra.data());
        std::printf("WritePixels     0x%08lX\n", static_cast<unsigned long>(hr));
    }
    if (SUCCEEDED(hr)) {
        hr = frame->Commit();
        std::printf("FrameCommit     0x%08lX\n", static_cast<unsigned long>(hr));
    }
    if (SUCCEEDED(hr)) {
        hr = encoder->Commit();
        std::printf("EncoderCommit   0x%08lX\n", static_cast<unsigned long>(hr));
    }

    std::printf("file exists: %d\n", GetFileAttributesW(out.c_str()) != INVALID_FILE_ATTRIBUTES);
    if (frame) frame->Release();
    if (props) props->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (bitmap) bitmap->Release();
    factory->Release();
    CoUninitialize();
    return 0;
}
