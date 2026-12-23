// render_helper.cpp — 233Render.exe
// 把任意 Qt 支持的格式（重点是 SVG）渲染成 PNG。
// 为什么需要独立进程：资源管理器缩略图处理器跑在 dllhost 里，不能链 Qt；
// 而 SVG 光栅化需要 Qt 的 qsvg 插件或 Direct2D，直接塞进 dllhost 太危险。
// 失败/超时都由调用方（233View.Thumb.dll）兜成图标，不影响资源管理器。
#include <QGuiApplication>
#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QString>
#include <QStringList>

#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <fcntl.h>
#include <io.h>

namespace {

// 用 Illustrator 把"未勾 PDF 兼容"的 .ai 另存成 PDF 兼容版本。
// 走 COM + DoJavaScript：Illustrator 的脚本接口是把工作交给它自己的引擎，
// 比我们解析 AI 私有格式可靠得多。
bool ConvertAiWithIllustrator(const QString& inPath, const QString& outPath, QString& err) {
    CLSID clsid{};
    if (FAILED(CLSIDFromProgID(L"Illustrator.Application", &clsid))) {
        err = QStringLiteral("Illustrator 未安装（找不到 ProgID）");
        return false;
    }

    IDispatch* app = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch,
                                reinterpret_cast<void**>(&app))) ||
        !app) {
        err = QStringLiteral("无法连接 Illustrator");
        return false;
    }

    // 注意：只操作我们自己的临时文档，绝不触碰用户已经打开的文件
    const QString jsx = QStringLiteral(
                            "#target illustrator\n"
                            "(function(){\n"
                            "  var prev = app.userInteractionLevel;\n"
                            "  app.userInteractionLevel = UserInteractionLevel.DONTDISPLAYALERTS;\n"
                            "  var src = new File(\"%1\");\n"
                            "  var dst = new File(\"%2\");\n"
                            "  var doc = app.open(src);\n"
                            "  var o = new IllustratorSaveOptions();\n"
                            "  o.pdfCompatible = true;\n"
                            "  o.embedICCProfile = false;\n"
                            "  o.compressed = true;\n"
                            "  doc.saveAs(dst, o);\n"
                            "  doc.close(SaveOptions.DONOTSAVECHANGES);\n"
                            "  app.userInteractionLevel = prev;\n"
                            "})();")
                            .arg(QString(inPath).replace('\\', '/'),
                                 QString(outPath).replace('\\', '/'));

    OLECHAR* name = const_cast<OLECHAR*>(L"DoJavaScript");
    DISPID dispid = 0;
    bool ok = false;
    if (SUCCEEDED(app->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &dispid))) {
        VARIANT arg;
        VariantInit(&arg);
        arg.vt = VT_BSTR;
        arg.bstrVal = SysAllocString(reinterpret_cast<const OLECHAR*>(jsx.utf16()));

        DISPPARAMS params{&arg, nullptr, 1, 0};
        VARIANT result;
        VariantInit(&result);
        const HRESULT hr = app->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                                       &params, &result, nullptr, nullptr);
        VariantClear(&result);
        VariantClear(&arg);
        ok = SUCCEEDED(hr);
        if (!ok) err = QStringLiteral("Illustrator 执行脚本失败");
    } else {
        err = QStringLiteral("Illustrator 不支持 DoJavaScript");
    }

    app->Release();
    return ok;
}

// 让 Illustrator 打开文档、回报画板矩形与实际内容边界，写成一行行文本。
// 只读取信息，不修改、不保存用户文件。
bool ProbeAiBoundsWithIllustrator(const QString& inPath, const QString& outPath, QString& err) {
    CLSID clsid{};
    if (FAILED(CLSIDFromProgID(L"Illustrator.Application", &clsid))) {
        err = QStringLiteral("Illustrator 未安装");
        return false;
    }

    IDispatch* app = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch,
                                reinterpret_cast<void**>(&app))) ||
        !app) {
        err = QStringLiteral("无法连接 Illustrator");
        return false;
    }

    // 注意：不要用 IIFE 包住，DoJavaScript 只取顶层最后一条语句的值。
    // 坐标是 Illustrator 的约定：artboardRect = [left, top, right, bottom]，y 向下为负。
    const QString jsx = QStringLiteral(
                            "#target illustrator\n"
                            "var __v233_prev = app.userInteractionLevel;\n"
                            "app.userInteractionLevel = UserInteractionLevel.DONTDISPLAYALERTS;\n"
                            "var __v233_doc = app.open(new File(\"%1\"));\n"
                            "var __v233_out = new File(\"%2\");\n"
                            "var __v233_abs = __v233_doc.artboards;\n"
                            "var __v233_l = 1e9, __v233_t = -1e9, __v233_r = -1e9, __v233_b = 1e9;\n"
                            "var __v233_i;\n"
                            "var __v233_lines = \"artboards=\" + __v233_abs.length + \"\\n\";\n"
                            "for (__v233_i = 0; __v233_i < __v233_abs.length; __v233_i++) {\n"
                            "  var __v233_a = __v233_abs[__v233_i].artboardRect;\n"
                            "  __v233_lines += \"a=\" + __v233_a.join(\",\") + \"\\n\";\n"
                            "  if (__v233_a[0] < __v233_l) __v233_l = __v233_a[0];\n"
                            "  if (__v233_a[1] > __v233_t) __v233_t = __v233_a[1];\n"
                            "  if (__v233_a[2] > __v233_r) __v233_r = __v233_a[2];\n"
                            "  if (__v233_a[3] < __v233_b) __v233_b = __v233_a[3];\n"
                            "}\n"
                            "var __v233_v = __v233_doc.visibleBounds;\n"
                            "var __v233_ov = 0, __v233_d;\n"
                            "__v233_d = __v233_l - __v233_v[0]; if (__v233_d > __v233_ov) __v233_ov = __v233_d;\n"
                            "__v233_d = __v233_v[1] - __v233_t; if (__v233_d > __v233_ov) __v233_ov = __v233_d;\n"
                            "__v233_d = __v233_v[2] - __v233_r; if (__v233_d > __v233_ov) __v233_ov = __v233_d;\n"
                            "__v233_d = __v233_b - __v233_v[3]; if (__v233_d > __v233_ov) __v233_ov = __v233_d;\n"
                            "__v233_lines += \"union=\" + [__v233_l, __v233_t, __v233_r, __v233_b].join(\",\") + \"\\n\";\n"
                            "__v233_lines += \"visible=\" + __v233_v.join(\",\") + \"\\n\";\n"
                            "__v233_lines += \"overflow=\" + __v233_ov + \"\\n\";\n"
                            "__v233_out.encoding = \"UTF-8\";\n"
                            "__v233_out.open(\"w\");\n"
                            "__v233_out.write(__v233_lines);\n"
                            "__v233_out.close();\n"
                            "__v233_doc.close(SaveOptions.DONOTSAVECHANGES);\n"
                            "app.userInteractionLevel = __v233_prev;\n"
                            "__v233_lines;\n")
                            .arg(QString(inPath).replace('\\', '/'),
                                 QString(outPath).replace('\\', '/'));

    OLECHAR* name = const_cast<OLECHAR*>(L"DoJavaScript");
    DISPID dispid = 0;
    bool ok = false;
    if (SUCCEEDED(app->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &dispid))) {
        VARIANT arg;
        VariantInit(&arg);
        arg.vt = VT_BSTR;
        arg.bstrVal = SysAllocString(reinterpret_cast<const OLECHAR*>(jsx.utf16()));

        DISPPARAMS params{&arg, nullptr, 1, 0};
        VARIANT result;
        VariantInit(&result);
        const HRESULT hr = app->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
                                       &params, &result, nullptr, nullptr);
        VariantClear(&result);
        VariantClear(&arg);
        ok = SUCCEEDED(hr);
        if (!ok) err = QStringLiteral("Illustrator 执行失败");
    } else {
        err = QStringLiteral("Illustrator 不支持 DoJavaScript");
    }

    app->Release();
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    // 纯离屏渲染，不需要真实 GUI，但 QImageReader 的插件加载需要 QGuiApplication
    QGuiApplication app(argc, argv);

    const QStringList args = QCoreApplication::arguments();
    QString in, out;
    int size = 512;
    bool aiConvert = false;
    bool aiBounds = false;
    bool exactSize = false;
    bool fitSize = false;

    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == "--ai-pdf") {
            aiConvert = true;
        } else if (args.at(i) == "--ai-bounds") {
            aiBounds = true;
        } else if (args.at(i) == "--fit") {
            fitSize = true;
        } else if (args.at(i) == "--exact") {
            exactSize = true;
        } else if (args.at(i) == "--in" && i + 1 < args.size()) {
            in = args.at(++i);
        } else if (args.at(i) == "--out" && i + 1 < args.size()) {
            out = args.at(++i);
        } else if (args.at(i) == "--size" && i + 1 < args.size()) {
            size = args.at(++i).toInt();
        }
    }

    if (in.isEmpty() || out.isEmpty()) {
        std::fprintf(stderr,
                     "usage: 233Render --in <file> --out <png> [--size N]\n"
                     "       233Render --ai-pdf --in <file.ai> --out <file.ai>\n");
        return 1;
    }
    if (size <= 0) size = 512;

    // 用 Illustrator 把未含 PDF 兼容数据的 .ai 转成兼容版本
    if (aiConvert) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        QString err;
        const bool ok = ConvertAiWithIllustrator(in, out, err);
        CoUninitialize();
        if (!ok) {
            std::fprintf(stderr, "convert failed: %s\n", err.toUtf8().constData());
            return 4;
        }
        return 0;
    }

    // 探测"画板外是否还有内容"
    if (aiBounds) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        QString err;
        const bool ok = ProbeAiBoundsWithIllustrator(in, out, err);
        CoUninitialize();
        if (!ok) {
            std::fprintf(stderr, "bounds probe failed: %s\n", err.toUtf8().constData());
            return 5;
        }
        return 0;
    }

    QImageReader reader(in);
    reader.setAutoTransform(true);

    // --exact：强制按 --size 输出（不足则放大）。图标生成要用：SVG 是矢量，
    // 放大到 256 依然清晰；默认路径只缩不放，那是缩略图的需要。
    if (exactSize && size > 0) {
        reader.setScaledSize(QSize(size, size));
    }

    const QSize native = reader.size();
    if (native.isValid() && native.width() > 0 && native.height() > 0) {
        if (fitSize || native.width() > size || native.height() > size) {
            QSize target = native;
            target.scale(size, size, Qt::KeepAspectRatio);
            if (!exactSize) reader.setScaledSize(target);
        }
    }

    QImage img = reader.read();
    if (img.isNull()) {
        // 有些 SVG 没有 width/height 只有 viewBox，size() 无效：退一步指定缩放尺寸
        QImageReader retry(in);
        retry.setAutoTransform(true);
        retry.setScaledSize(QSize(size, size));
        img = retry.read();
    }
    if (img.isNull()) {
        std::fprintf(stderr, "cannot decode: %s\n", reader.errorString().toUtf8().constData());
        return 2;
    }

    if (img.format() != QImage::Format_ARGB32 && img.format() != QImage::Format_RGB32) {
        img = img.convertToFormat(QImage::Format_ARGB32);
    }

    // --out - 表示把 PNG 直接写到 stdout。
    // 这样可以完全不碰磁盘：不用临时文件、不用清理、也避开各种写入受限的环境。
    if (out == QStringLiteral("-")) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!img.save(&buffer, "PNG")) {
            std::fprintf(stderr, "cannot encode png\n");
            return 3;
        }
        buffer.close();
        _setmode(_fileno(stdout), _O_BINARY);
        const size_t written = std::fwrite(png.constData(), 1, png.size(), stdout);
        std::fflush(stdout);
        return written == static_cast<size_t>(png.size()) ? 0 : 4;
    }

    if (!img.save(out, "PNG")) {
        std::fprintf(stderr, "cannot save: %s\n", out.toUtf8().constData());
        return 3;
    }
    return 0;
}
