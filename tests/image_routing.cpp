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
#include "cache_store.h"
#include <QDateTime>
#include <QDir>
#include "v233/decoder_registry.h"

using Microsoft::WRL::ComPtr;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)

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
static void Badge(IClassFactory* factory, const QString& path, int side, unsigned color,
                  int expectedSide, Source source = Source::File) {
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
    HBITMAP bitmap{};
    WTS_ALPHATYPE alpha{};
    CHECK(SUCCEEDED(thumb->GetThumbnail(side, &bitmap, &alpha)) && bitmap);
    BITMAP info{};
    CHECK(GetObjectW(bitmap, sizeof(info), &info) && info.bmBits && info.bmBitsPixel == 32);
    // A large cache slot must not introduce padding around the small image.
    const int requested = side;
    CHECK(info.bmWidth == expectedSide && info.bmHeight == info.bmWidth);
    side = info.bmWidth;
    auto* pixels = static_cast<const unsigned*>(info.bmBits);
    int count = 0, right = 0, bottom = 0;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            if (pixels[y * side + x] != color) continue;
            ++count;
            right = qMax(right, x);
            bottom = qMax(bottom, y);
        }
    }
    DeleteObject(bitmap);
    std::printf("slot=%d expected=%08x pixels=%d right=%d bottom=%d\n",
                requested, color, count, right, bottom);
    CHECK(count > 10);
    CHECK(right > side * 4 / 5 && bottom > side * 4 / 5);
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
    constexpr unsigned green = 0xff163b2d, brown = 0xff8a4200;
    Badge(factory.Get(), file, 96, green, 96);
    Badge(factory.Get(), file, 512, green, 100);
    Badge(factory.Get(), wrong, 256, brown, 100);
    Badge(factory.Get(), wrong, 256, green, 100, Source::Anonymous);
    Badge(factory.Get(), file, 256, brown, 100, Source::NameOnly);
    Badge(factory.Get(), vector, 96, green, 96);
    Badge(factory.Get(), retry, 384, green, 384);
    factory.Reset();
    QCoreApplication::setLibraryPaths(originalPaths);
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
