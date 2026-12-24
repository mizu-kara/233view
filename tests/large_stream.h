// Regression fixtures for the anonymous IStream path. No large files on disk.
// Included by image_routing.cpp after CHECK and the WIC/Qt test helpers.
#pragma once
#include <wrl/implements.h>
#include <QDataStream>
#include <QBuffer>
#include <algorithm>

namespace large_stream {
using namespace Microsoft::WRL;

// Combine small buffers with zero-filled gaps, or borrow a local test file.
// Deliberately withhold the filename so success cannot depend on reopening it.
class Input final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IStream> {
public:
    QFile file;
    QByteArray head, tail;
    qint64 length = 0, pos = 0, bytes = 0;
    unsigned reads = 0;
    HRESULT STDMETHODCALLTYPE Read(void* dest, ULONG count, ULONG* read) override {
        if (!dest || !read || pos < 0 || pos > length) return STG_E_READFAULT;
        const auto n = std::min<qint64>({count, length-pos, reads ? 524288 : 8388608});
        ++reads;
        if (file.isOpen()) {
            if (!file.seek(pos) || file.read(static_cast<char*>(dest), n) != n) return STG_E_READFAULT;
        } else {
            std::memset(dest, 0, size_t(n));
            auto copy = [&](qint64 base, const QByteArray& buf) {
                const auto start = std::max(pos, base);
                const auto end = std::min(pos+n, base+buf.size());
                if (end > start) std::memcpy(static_cast<char*>(dest)+(start-pos),
                                              buf.constData()+(start-base), size_t(end-start));
            };
            copy(0,head); copy(length-tail.size(),tail);
        }
        *read = ULONG(n);
        bytes += n;
        pos += n;
        return n == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* at) override {
        if (origin != STREAM_SEEK_SET || move.QuadPart < 0 || move.QuadPart > length)
            return STG_E_SEEKERROR;
        pos = move.QuadPart;
        if (at) at->QuadPart = ULONGLONG(pos);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* stat, DWORD) override {
        *stat = {};
        stat->type = STGTY_STREAM;
        stat->cbSize.QuadPart = ULONGLONG(length);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Revert() override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Clone(IStream**) override {return E_NOTIMPL;}
};

static QImage Render(IClassFactory* factory, Input& data, int side) {
    data.pos = data.bytes = data.reads = 0;
    ComPtr<IThumbnailProvider> thumb;
    CHECK(SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&thumb))));
    ComPtr<IInitializeWithStream> init;
    CHECK(SUCCEEDED(thumb.As(&init)) && SUCCEEDED(init->Initialize(&data, STGM_READ)));
    HBITMAP bitmap{};
    WTS_ALPHATYPE alpha{};
    const auto hr = thumb->GetThumbnail(side, &bitmap, &alpha);
    std::printf("stream %lld -> %d px, read %lld bytes in %u calls, hr=%08lx\n",
                data.length, side, data.bytes, data.reads, hr);
    if (FAILED(hr) || !bitmap) return {};
    BITMAP info{};
    CHECK(GetObjectW(bitmap, sizeof(info), &info) && info.bmBits && info.bmBitsPixel == 32);
    CHECK(info.bmWidth == side && info.bmHeight == side && alpha == WTSAT_ARGB);
    const auto image = QImage(static_cast<const uchar*>(info.bmBits),side,side,info.bmWidthBytes,
                              QImage::Format_ARGB32_Premultiplied).copy();
    DeleteObject(bitmap);
    return image;
}

static void Run(IClassFactory* factory) {
    // Fake PSD and PSB with 12 MiB of XMP, a very large layer section,
    // and a 2x2 uncompressed red composite at the end.
    for (bool psb : {false,true}) {
        const auto data = Make<Input>();
        data->length = psb ? (5LL << 30) : (450LL << 20);
        data->tail = QByteArray::fromHex("0000 ffffffff 00000000 00000000");
        QDataStream out(&data->head, QIODevice::WriteOnly);
        const quint32 pad = 12u << 20;
        out << quint32(0x38425053) << quint16(psb ? 2 : 1) << quint32(0) << quint16(0);
        out << quint16(3) << quint32(2) << quint32(2) << quint16(8) << quint16(3) << quint32(0);
        out << quint32(12+pad) << quint32(0x3842494d) << quint16(1060) << quint16(0) << pad;
        data->head.append(QByteArray(pad,0));
        CHECK(out.device()->seek(data->head.size()));
        const auto lm = data->length - data->head.size() - data->tail.size() - (psb ? 8 : 4);
        if (psb) out << quint64(lm);
        else out << quint32(lm);
        const auto img = Render(factory, *data.Get(), 256);
        CHECK(!img.isNull() && img.pixelColor(128,128).red() > 240 && img.pixelColor(128,128).green() < 15);
        CHECK(data->bytes < (9 << 20));
        data->head[data->head.size()-(psb ? 8 : 4)] = char(-1);
        CHECK(Render(factory, *data.Get(), 96).isNull());
    }

    // An embedded preview after a large XMP record, with no merged image.
    // Use a locally generated JPEG and odd-length padding, never a user file.
    {
        QImage blue(160,80,QImage::Format_RGB32);
        blue.fill(Qt::blue);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        CHECK(buffer.open(QIODevice::WriteOnly) && blue.save(&buffer, "JPEG"));
        auto data = Make<Input>();
        data->length = 320LL << 20;
        QDataStream out(&data->head, QIODevice::WriteOnly);
        const quint32 pad = (9u << 20) - 1;
        const quint32 bytes = quint32(jpeg.size()) + 28;
        out << quint32(0x38425053) << quint16(1) << quint32(0) << quint16(0);
        out << quint16(3) << quint32(800) << quint32(1600) << quint16(8) << quint16(3) << quint32(0);
        out << quint32(12+pad+1+12+bytes+(bytes&1)) << quint32(0x3842494d) << quint16(1060) << quint16(0) << pad;
        data->head.append(QByteArray(pad+1,0));
        CHECK(out.device()->seek(data->head.size()));
        out << quint32(0x3842494d) << quint16(1036) << quint16(0) << bytes;
        out << quint32(1) << quint32(160) << quint32(80) << quint32(480) << quint32(38400)
            << quint32(jpeg.size()) << quint16(24) << quint16(1);
        out.writeRawData(jpeg.constData(), int(jpeg.size()));
        if (bytes & 1) out << quint8(0);
        out << quint32(data->length-data->head.size()-4);
        for (int side : {96,256}) {
            const auto img = Render(factory, *data.Get(), side);
            CHECK(!img.isNull() && img.pixelColor(side/2, side/2).blue() > 240 &&
                  img.pixelColor(side/2, side/2).red() < 15);
            CHECK(data->bytes < (9 << 20));
        }
    }

    // A valid red PDF page with an unused stream separating it from the xref.
    auto pdf = Make<Input>();
    pdf->head = "%PDF-1.4\n";
    QByteArray xref = "xref\n0 6\n0000000000 65535 f \n";
    auto object = [&](int id, const QByteArray& contents) {
        xref += QByteArray::number(pdf->head.size()).rightJustified(10,'0') + " 00000 n \n";
        pdf->head += QByteArray::number(id) + " 0 obj\n" + contents;
    };
    object(1, "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    object(2, "<< /Type /Pages /Count 1 /Kids [3 0 R] >>\nendobj\n");
    object(3, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources <<>> /Contents 4 0 R >>\nendobj\n");
    const QByteArray red = "1 0 0 rg 0 0 100 100 re f\n";
    object(4, "<< /Length " + QByteArray::number(red.size()) + " >>\nstream\n" + red + "endstream\nendobj\n");
    const int padding = 240 << 20;
    object(5,"<< /Length " + QByteArray::number(padding) + " >>\nstream\n");
    pdf->tail = "\nendstream\nendobj\n";
    const auto xrefPos = pdf->head.size() + padding + pdf->tail.size();
    pdf->tail += xref + "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xrefPos) + "\n%%EOF\n";
    pdf->length = pdf->head.size() + padding + pdf->tail.size();
    const auto image = Render(factory, *pdf.Get(), 96);
    CHECK(!image.isNull() && image.pixelColor(48,48).red() > 240 && image.pixelColor(48,48).green() < 15);
    CHECK(pdf->bytes < (9 << 20));
    std::puts("PASS: anonymous PSD/PSB/PDF streams, bounded reads and malformed layer offsets");

    // Optional local-only fixtures. Never save source bytes or rendered pixels.
    for (const auto& key : {"V233_TEST_LARGE_PSD","V233_TEST_LARGE_PDF"}) {
        const auto path = qEnvironmentVariable(key);
        if (path.isEmpty()) continue;
        auto real = Make<Input>();
        real->file.setFileName(path);
        CHECK(real->file.open(QIODevice::ReadOnly));
        real->length = real->file.size();
        for (int side : {96,256,768}) {
            const auto img = Render(factory, *real.Get(), side);
            CHECK(!img.isNull());
            const auto label = img.pixel(2,1);
            int nonwhite = 0;
            for (int y=side/6; y<side; ++y)
                for (int x=0;x<side;++x) if(qGray(img.pixel(x,y)) < 240) ++nonwhite;
            std::printf("banner=%08x contentPixels=%d\n",label,nonwhite);
            CHECK(nonwhite > 0 && real->bytes < real->length);
        }
    }
}
}  // namespace large_stream
