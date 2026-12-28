#include <windows.h>
#include <shlwapi.h>
#include <thumbcache.h>
#include <wrl/client.h>
#include <QCoreApplication>
#include <QFile>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>
#include "image_loader.h"
#include "ui/tokens.h"
#include "cache_store.h"
#include <QDateTime>
#include <QDir>
#include "v233/decoder_registry.h"

using Microsoft::WRL::ComPtr;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)

#include "large_stream.h"

static void Write(const QString& path, const QByteArray& data) {
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly));
    CHECK(file.write(data) == data.size());
}

static void Open(const QString& path, const char* expected) {
    QImage image;
    ImageMeta meta;
    QString error;
    const bool ok = LoadImageFile(path, 0, image, meta, error, 256);
    std::printf("%s -> %s %dx%d %s\n", qPrintable(path), qPrintable(meta.formatName),
                image.width(), image.height(), qPrintable(error));
    if (path.endsWith(".tif")) CHECK(meta.note.contains("WIC") && image.size() == QSize(2, 2));
    CHECK(ok && !image.isNull() && meta.formatName == QString::fromLatin1(expected));
}

// Call the just-built DLL directly. No Shell registration or cache required.
enum class Source { File, Anonymous, NameOnly };
static QImage Thumbnail(IClassFactory* factory, const QString& path, int side,
                        Source source = Source::File) {
    ComPtr<IThumbnailProvider> thumb;
    CHECK(SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&thumb))));
    if (source != Source::File) {
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly));
        auto data = f.readAll();
        ComPtr<IStream> stream;
        ComPtr<ILockBytes> backing;
        ComPtr<IStorage> storage;
        if (source == Source::NameOnly) {
            constexpr DWORD mode = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
            CHECK(SUCCEEDED(CreateILockBytesOnHGlobal(nullptr, TRUE, &backing)));
            CHECK(SUCCEEDED(StgCreateDocfileOnILockBytes(backing.Get(), mode, 0, &storage)));
            CHECK(SUCCEEDED(storage->CreateStream(L"only.svg", mode, 0, 0, &stream)));
            CHECK(SUCCEEDED(stream->Write(data.data(), ULONG(data.size()), nullptr)));
            CHECK(SUCCEEDED(stream->Seek({}, STREAM_SEEK_SET, nullptr)));
        } else {
            stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(data.data()), UINT(data.size())));
        }
        ComPtr<IInitializeWithStream> init;
        CHECK(SUCCEEDED(thumb.As(&init)) && SUCCEEDED(init->Initialize(stream.Get(), STGM_READ)));
    } else {
        ComPtr<IInitializeWithFile> init;
        CHECK(SUCCEEDED(thumb.As(&init)) &&
              SUCCEEDED(init->Initialize(path.toStdWString().c_str(), STGM_READ)));
    }
    // Both interfaces share a single initialization, even across input types.
    ComPtr<IInitializeWithFile> secondFile;
    ComPtr<IInitializeWithStream> secondStream;
    ComPtr<IStream> empty;
    empty.Attach(SHCreateMemStream(nullptr, 0));
    CHECK(empty && SUCCEEDED(thumb.As(&secondFile)) && SUCCEEDED(thumb.As(&secondStream)));
    CHECK(secondFile->Initialize(L"unused.svg", STGM_READ) == HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED));
    CHECK(secondStream->Initialize(empty.Get(), STGM_READ) == HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED));
    HBITMAP bitmap{};
    WTS_ALPHATYPE alpha{};
    CHECK(SUCCEEDED(thumb->GetThumbnail(side, &bitmap, &alpha)) && bitmap);
    BITMAP info{};
    CHECK(GetObjectW(bitmap, sizeof(info), &info) && info.bmBits && info.bmBitsPixel == 32);
    CHECK(info.bmWidth == qMin(1024, side) && info.bmHeight == info.bmWidth);
    const QImage result = QImage(static_cast<const uchar*>(info.bmBits), info.bmWidth, info.bmHeight,
                                 info.bmWidthBytes, QImage::Format_ARGB32_Premultiplied).copy();
    DeleteObject(bitmap);
    return result;
}

// Fixtures below contain flat colors. The top must span the complete slot,
// including both corners. Colored lettering must stay centered inside that band.
static int Banner(const QImage& img, QRgb color) {
    int s = img.width(), height = 0;
    CHECK(s >= 16 && s == img.height());
    while (height < s && img.pixel(0, height) == color) ++height;
    CHECK(height >= 6 && height <= s / 2);
    if (s >= 80) CHECK(qAbs(8 * height - s) <= 4);
    int left = s, right = -1, top = s, bottom = -1;
    for (int y = 0; y < height; ++y) {
        CHECK(img.pixel(s - 1, y) == color);
        for (int x = 0; x < s; ++x) {
            QRgb p = img.pixel(x, y);
            CHECK(qAlpha(p) == 255);
            if (p == color) continue;
            CHECK(qRed(p) >= qRed(color) && qGreen(p) >= qGreen(color) && qBlue(p) >= qBlue(color));
            left = qMin(left, x); right = qMax(right, x);
            top = qMin(top, y); bottom = qMax(bottom, y);
        }
    }
    CHECK(right > left && bottom > top);
    CHECK(qAbs(left + right + 1 - s) <= 2 && qAbs(top + bottom + 1 - height) <= 2);
    for (int y = height; y < s; ++y)
        for (int x = 0; x < s; ++x) {
            const QRgb p = img.pixel(x, y);
            CHECK(p != color);
        }
    return height;
}

// Explorer can downsample a previously cached larger thumbnail instead of
// asking the provider again. Test both paths on the same white fixture.
struct LabelMetrics { int band, cap, strong; };
static LabelMetrics MeasureLabel(const QImage& image, QRgb bg) {
    const int side = image.width();
    const auto sum = [](QRgb p) { return qRed(p) + qGreen(p) + qBlue(p); };
    int contrast = 0;
    for (const auto& style : v233::ui::badge::kFormats)
        if (style.bg == bg) contrast = sum(style.fg) - sum(bg);
    CHECK(contrast > 0);
    auto strength = [bg, contrast](QRgb p) {
        const int base = qRed(bg) + qGreen(bg) + qBlue(bg);
        return 100 * (qRed(p) + qGreen(p) + qBlue(p) - base) / contrast;
    };
    int band = 0, strong = 0, top = side, bottom = -1;
    while (band < side && strength(image.pixel(2, band)) < 50) ++band;
    for (int y = 0; y < band; ++y) {
        // Exclude the last row when resampling blends in the white content.
        if (strength(image.pixel(2, y)) > 15) continue;
        for (int x = side / 4; x < side * 3 / 4; ++x) {
            const int ink = strength(image.pixel(x, y));
            if (ink >= 40) { top = qMin(top, y); bottom = qMax(bottom, y); }
            if (ink >= 68) ++strong;
        }
    }
    return {band, bottom - top + 1, strong};
}

static void CheckCachedLabel(const QImage& from, QRgb bg) {
    for (int target : {90,96,120,144,168,192}) {
        if (from.width() < target) continue;
        const auto label = MeasureLabel(from.scaled(target, target, Qt::IgnoreAspectRatio,
                                                    Qt::SmoothTransformation), bg);
        CHECK(qAbs(label.band - qRound(target / 8.0)) <= 1);
        CHECK(qAbs(label.cap - qRound(target / 12.0)) <= 1);
        CHECK(label.strong >= 8);
    }
}

static void BannerMatrix(IClassFactory* factory, const QTemporaryDir& temp, const QString& file) {
    // These PNG copies deliberately use different extensions. This isolates the
    // label selection from machine-specific codecs (e.g. HEIC) and 3D loading.
    struct Case { const char* ext; QRgb color; };
    constexpr Case cases[] = {
        {"png",0xff163b2d}, {"psd",0xff0c1a2b}, {"psb",0xff0b1b2b}, {"jpg",0xff472916},
        {"jpeg",0xff472916}, {"gif",0xff48243a}, {"bmp",0xff343946}, {"tif",0xff382c55},
        {"tiff",0xff382c55}, {"ai",0xff2e1a00}, {"pdf",0xffb30b00}, {"eps",0xff3a3a3a},
        {"svg",0xff8a4200}, {"heic",0xff173e3d}, {"heif",0xff173e3d}, {"avif",0xff304522},
        {"jxr",0xff492954}, {"wdp",0xff492954}, {"fbx",0xff00313d}, {"glb",0xff00313d},
        {"gltf",0xff00313d}, {"obj",0xff00313d}, {"stl",0xff00313d}
    };
    for (const auto& entry : cases) {
        auto path = temp.filePath("label." + QString::fromLatin1(entry.ext));
        CHECK(QFile::copy(file, path));
        for (int s : {16,24,32,48,60,72,84,96,120,128,144,168,192,256,320,384,448,512}) {
            const auto img = Thumbnail(factory, path, s);
            const int bar = Banner(img, entry.color);
            if (s == 96 || s == 256 || s == 512) CheckCachedLabel(img, entry.color);
            // No pill, stroke or shadow may remain anywhere in a white preview.
            for (int y = bar; y < s; ++y)
                for (int x = 0; x < s; ++x) CHECK(img.pixel(x,y) == 0xffffffff);
        }
    }
    std::puts("PASS: 23 extensions x 18 physical sizes, centered text and no corner pixels");
    std::puts("PASS: 23 labels stay legible after cached thumbnail downsampling");
    // Same content geometry at all resolutions, including narrow and tiny inputs.
    const QSize sources[] = {{1,1},{8,4},{4,8},{512,8},{8,512},{1024,768},{1920,1080},
                             {2560,1440},{3840,2160},{4096,2160},{1080,1920},{2160,3840}};
    for (const auto& size : sources) {
        QImage input(size, QImage::Format_ARGB32);
        input.fill(QColor(34, 72, 123));
        const auto path = temp.filePath("geometry.png");
        CHECK(input.save(path));
        for (int s : {32,48,96,144,256,384,512}) {
            const auto img = Thumbnail(factory, path, s);
            const int bar = Banner(img, 0xff163b2d);
            QRect bounds;
            for (int y = bar; y < s; ++y)
                for (int x = 0; x < s; ++x)
                    if (qRed(img.pixel(x,y)) < 120) bounds |= QRect(x,y,1,1);
            CHECK(!bounds.isEmpty());
            double scale = qMin(double(s) / size.width(), double(s - bar) / size.height());
            CHECK(qAbs(bounds.width() - qMax(1, qRound(scale * size.width()))) <= 1);
            CHECK(qAbs(bounds.height() - qMax(1, qRound(scale * size.height()))) <= 1);
            CHECK(qAbs(bounds.left() + bounds.right() + 1 - s) <= 1);
            CHECK(qAbs(bounds.top() + bounds.bottom() + 1 - s - bar) <= 1);
        }
    }
    std::puts("PASS: 12 input resolutions/aspect ratios x 7 shell sizes");
    const auto clear = temp.filePath("clear.png");
    QImage empty(48,48,QImage::Format_ARGB32);
    empty.fill(Qt::transparent);
    CHECK(empty.save(clear));
    for (int s : {96,256,768,1024,2048}) {
        const auto img = Thumbnail(factory, clear, s);
        const int bar = Banner(img, 0xff163b2d);
        bool checker = false;
        for (int x = 0; x < img.width(); ++x)
            checker |= img.pixel(x, bar + 1) == 0xffcccccc;
        CHECK(checker && img.pixel(0, bar + 1) == 0xffffffff);
    }
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    QTemporaryDir temp(app.applicationDirPath() + "/fixtures-XXXXXX");
    CHECK(temp.isValid());
    // Cache cleanup uses a private directory. User content and settings
    // must survive automatic and manual cleanup.
    CHECK(QDir(temp.path()).mkdir("thumbs") && QDir(temp.path()).mkdir("ai"));
    const auto oldest = temp.filePath("ai/1234567890abcdef.ai");
    const auto recent = temp.filePath("thumbs/0123456789abcdef0123456789abcdef.png");
    const auto source = temp.filePath("ai/poster.ai");
    Write(source, "user");
    Write(oldest, QByteArray(40, 'a'));
    Write(recent, QByteArray(80, 'b'));
    QFile old(oldest);
    CHECK(old.open(QIODevice::ReadWrite));
    CHECK(old.setFileTime(QDateTime::currentDateTimeUtc().addDays(-2), QFileDevice::FileModificationTime));
    old.close();
    CHECK(v233::cache::Usage(temp.path()).second == 2);
    CHECK(v233::cache::Trim(temp.path(), 0) == 120);
    CHECK(v233::cache::Trim(temp.path(), 120) == 120);
    CHECK(v233::cache::Trim(temp.path(), 100) == 80);
    CHECK(!QFile::exists(oldest) && QFile::exists(recent));
    CHECK(v233::cache::Trim(temp.path(), 0, true) == 0);
    CHECK(QFile::exists(source) && !QFile::exists(recent));
    const auto originalPaths = QCoreApplication::libraryPaths();
    QCoreApplication::setLibraryPaths({temp.path()});
    QImage png(100, 100, QImage::Format_ARGB32);
    png.fill(Qt::white);
    png.setText("Comment", "<svg xmlns='http://www.w3.org/2000/svg'/>");
    const QString file = temp.filePath("original.png");
    const QString wrong = temp.filePath("wrong.svg");
    const QString vector = temp.filePath("vector.png");
    const QString retry = temp.filePath("retry.png");
    CHECK(png.save(file, "PNG") && QFile::copy(file, wrong));
    Write(vector, R"(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100"><rect width="100" height="100" fill="red"/></svg>)");
    Write(retry, QByteArray("V233TEST") + QByteArray(70000, 'x') + '!');
    // Force the real Windows WIC fallback by hiding Qt's optional TIFF plugin.
    const auto tiff = temp.filePath("fallback.tif");
    Write(tiff, QByteArray::fromHex(
        "49492a00080000000a0000010400010000000200000001010400010000000200000002010300"
        "0300000086000000030103000100000001000000060103000100000002000000110104000100"
        "00008c0000001501030001000000030000001601040001000000020000001701040001000000"
        "0c0000001c010300010000000100000000000000080008000800ff0000ff0000ff0000ff0000"));
    Open(tiff, "TIFF");
    // Append a second TIFF directory with a distinct blue page. WIC must
    // honor explicit page selection even when the Qt TIFF plugin is absent.
    QFile single(tiff);
    CHECK(single.open(QIODevice::ReadOnly));
    auto multi = single.readAll();
    single.close();
    CHECK(multi.size() == 152);
    auto second = multi.mid(8);
    multi[130] = char(152);  // next IFD
    second[34] = char(22); second[35] = 1;  // BitsPerSample, 134 + 144
    second[70] = char(28); second[71] = 1;  // StripOffsets, 140 + 144
    second.replace(132, 12, QByteArray::fromHex("0000ff0000ff0000ff0000ff"));
    Write(tiff, multi + second);
    auto checkPages = [&] {
        for (int i : {0, 1, 0}) {
            QImage page;
            ImageMeta meta;
            QString error;
            CHECK(LoadImageFile(tiff, i, page, meta, error, 256));
            CHECK(meta.pageCount == 2 && meta.pageIndex == i);
            CHECK(page.pixelColor(0, 0) == (i ? QColor(Qt::blue) : QColor(Qt::red)));
        }
    };
    checkPages();
    Open(file, "PNG");
    Open(wrong, "PNG");
    Open(vector, "SVG");
    Open(retry, "SVG");
    CHECK(v233::plugin::All().size() >= 5);
    const uint8_t text[] = "v 1 2 3\n";
    CHECK(!v233::plugin::PickForPath(L"fake.png", text, sizeof(text)-1));
    CHECK(v233::plugin::PickForPath(L"model.obj", text, sizeof(text)-1));
    const uint8_t signature[] = {137,80,78,71,13,10,26,10};
    CHECK(!v233::plugin::PickForPath(L"image.psd", signature, sizeof(signature)));
    CHECK(!v233::plugin::PickFor(signature, sizeof(signature)));

    auto dll = LoadLibraryW((app.applicationDirPath() + "/233View.Thumb.dll").toStdWString().c_str());
    CHECK(dll);
    auto getFactory = reinterpret_cast<decltype(&DllGetClassObject)>(
        reinterpret_cast<void*>(GetProcAddress(dll, "DllGetClassObject")));
    const CLSID clsid = {0x7F3B2C91,0x6E4D,0x4A85,{0x9C,0x1E,0x2B,0x8D,0x5F,0x70,0xA3,0xC4}};
    ComPtr<IClassFactory> factory;
    CHECK(getFactory && SUCCEEDED(getFactory(clsid, IID_PPV_ARGS(&factory))));
    constexpr unsigned green = 0xff163b2d, orange = 0xff8a4200;
    Banner(Thumbnail(factory.Get(), file, 96), green);
    Banner(Thumbnail(factory.Get(), file, 512), green);
    Banner(Thumbnail(factory.Get(), wrong, 256), orange);
    Banner(Thumbnail(factory.Get(), wrong, 256, Source::Anonymous), green);
    Banner(Thumbnail(factory.Get(), file, 256, Source::NameOnly), orange);
    Banner(Thumbnail(factory.Get(), vector, 96), green);
    Banner(Thumbnail(factory.Get(), retry, 384), green);
    BannerMatrix(factory.Get(), temp, file);

    const auto meshFile = temp.filePath("triangle.obj");
    Write(meshFile, "mtllib external.mtl\nv -1 -1 0\nv 1 -1 0\nv 0 1 0\nf 1 2 3\n");
    Banner(Thumbnail(factory.Get(), meshFile, 96, Source::Anonymous), 0xff00313d);
    const auto stlFile = temp.filePath("triangle.stl");
    Write(stlFile, "solid tri\nfacet normal 0 0 1\nouter loop\nvertex -1 -1 0\nvertex 1 -1 0\n"
                   "vertex 0 1 0\nendloop\nendfacet\nendsolid tri\n");
    Banner(Thumbnail(factory.Get(), stlFile, 96, Source::Anonymous), 0xff00313d);
    const auto models = qEnvironmentVariable("V233_MODEL_FIXTURES");
    if (!models.isEmpty()) {
        for (const auto& m : {std::pair{"stone.fbx",0xff00313du}, {"jewel.glb",0xff00313du},
                              {"quartz.gltf",0xff00313du}, {"facet.stl",0xff00313du},
                              {"mesh.obj",0xff00313du}}) {
            auto path = QDir(models).filePath(QString::fromLatin1(m.first));
            for (int side : {96,256}) {
                const auto model = Thumbnail(factory.Get(), path, side, Source::Anonymous);
                Banner(model, m.second);
                const QRgb center = model.pixel(side/2,side/2);
                CHECK(center != 0xffffffff && center != 0xffcccccc);
            }
        }
        std::puts("PASS: 5 self-contained model streams x 2 sizes");
    }
    QCoreApplication::setLibraryPaths(originalPaths);
    large_stream::Run(factory.Get());
    factory.Reset();
    checkPages();  // Also cover the installed Qt TIFF handler, if available.
    // Optional read-only sweep over local PNG collections, using the viewer loader.
    for (const QString& folder : app.arguments().mid(1)) {
        const QDir dir(folder);
        const auto names = dir.entryList({"*.png"}, QDir::Files);
        CHECK(!names.isEmpty());
        for (const auto& name : names) {
            QImage image;
            ImageMeta meta;
            QString error;
            CHECK(LoadImageFile(dir.filePath(name), 0, image, meta, error, 0));
            CHECK(!image.isNull() && meta.formatName == "PNG");
        }
        std::printf("PNG sweep: %d passed\n", int(names.size()));
    }

    CoUninitialize();
    return 0;
}
