// gen_fixtures.jsx — 用 Photoshop 生成各种色彩模式/位深的测试文件 + PNG 标准答案
// 由 Photoshop.exe 命令行直接执行：Photoshop.exe gen_fixtures.jsx
#target photoshop

(function () {
    var outDir = new Folder("F:/jiujiview/tests/fixtures/gen");
    if (!outDir.exists) outDir.create();
    var logFile = new File("F:/jiujiview/tests/fixtures/gen/gen_log.txt");
    logFile.open("w");
    function log(s) { logFile.writeln(s); }

    app.displayDialogs = DialogModes.NO;
    app.preferences.rulerUnits = Units.PIXELS;
    try {
        app.preferences.maximizeCompatibility = QueryStateType.ALWAYS;
    } catch (e) {
        log("maximizeCompatibility not settable: " + e.message);
    }

    // 画一组互相可区分的色块，方便肉眼和数值双重核对
    function paint(doc, isCmyk) {
        var specs = [
            [0, 0, 0m, 255, 0, 0], [0, 0, 0, 0, 255, 0], [0, 0, 0, 0, 0, 255]
        ];
        var cols = 6, rows = 3, w = doc.width / cols, h = doc.height / rows;
        var i, j;
        for (i = 0; i < cols; i++) {
            for (j = 0; j < rows; j++) {
                var r = doc.pathItems.rectangle(-j * h, i * w, w, h);
                r.filled = true;
                if (isCmyk) {
                    var c = new CMYKColor();
                    // 6x3 网格覆盖高饱和到淡色，便于发现通道串位
                    c.cyan = (i * 20) % 100;
                    c.magenta = (j * 35) % 100;
                    c.yellow = ((i + j) * 25) % 100;
                    c.black = (i === 5 ? 60 : 0);
                    r.fillColor = c;
                } else {
                    var rgb = new RGBColor();
                    rgb.red = Math.round((i / (cols - 1)) * 255);
                    rgb.green = Math.round((j / (rows - 1)) * 255);
                    rgb.blue = Math.round(((i + j) % 3) / 2 * 255);
                    r.fillColor = rgb;
                }
            }
        }
        // 叠一条半透明色带，用于检查 alpha 与混合
        var band = doc.pathItems.rectangle(-doc.height * 0.5, 0, doc.width, doc.height * 0.12);
        band.filled = true;
        if (isCmyk) {
            var bc = new CMYKColor(); bc.cyan = 0; bc.magenta = 100; bc.yellow = 100; bc.black = 0;
            band.fillColor = bc;
        } else {
            var brgb = new RGBColor(); brgb.red = 255; brgb.green = 40; brgb.blue = 40;
            band.fillColor = brgb;
        }
        band.opacity = 70;
    }

    function makeDoc(width, height, mode, bits, name, transparentBg) {
        var fillType = transparentBg ? NewDocumentMode.RGB : NewDocumentMode.RGB;
        var doc = app.documents.add(width, height, 72, name, fillType,
                                   DocumentFill.TRANSPARENT, 1.0, bits,
                                   mode);
        return doc;
    }

    function savePair(doc, baseName, denom) {
        var psdOpts = new PhotoshopSaveOptions();
        psdOpts.layers = true;
        psdOpts.embedColorProfile = true;
        psdOpts.alphaChannels = true;
        var psdPath = new File(outDir.fsName + "/" + baseName + ".psd");
        doc.saveAs(psdPath, psdOpts, true, Extension.LOWERCASE);
        log("saved " + psdPath.fsName);

        // PNG 标准答案：PS 自己做的色彩转换，作为比对基准
        var pngOpts = new PNGSaveOptions();
        var pngPath = new File(outDir.fsName + "/" + baseName + ".png");
        var dup = doc.duplicate(baseName + "_ref");
        dup.flatten();
        if (dup.mode !== DocumentMode.RGB) {
            dup.changeMode(ChangeMode.RGB);
        }
        dup.bitsPerChannel = BitsPerChannelType.EIGHT;
        dup.saveAs(pngPath, pngOpts, true, Extension.LOWERCASE);
        dup.close(SaveOptions.DONOTSAVECHANGES);
        log("saved " + pngPath.fsName);
    }

    var made = [];

    try {
        // 1) RGB 8 位（对照组）
        var d1 = makeDoc(600, 400, DocumentMode.RGB, BitsPerChannelType.EIGHT, "rgb8", false);
        paint(d1, false);
        savePair(d1, "rgb8", 255);
        d1.close(SaveOptions.DONOTSAVECHANGES);
        made.push("rgb8");

        // 2) CMYK 8 位
        var d2 = makeDoc(600, 400, DocumentMode.RGB, BitsPerChannelType.EIGHT, "cmyk8", false);
        paint(d2, false);
        d2.changeMode(ChangeMode.CMYK);
        paint(d2, true);
        savePair(d2, "cmyk8", 255);
        d2.close(SaveOptions.DONOTSAVECHANGES);
        made.push("cmyk8");

        // 3) RGB 16 位
        var d3 = makeDoc(600, 400, DocumentMode.RGB, BitsPerChannelType.SIXTEEN, "rgb16", false);
        paint(d3, false);
        savePair(d3, "rgb16", 255);
        d3.close(SaveOptions.DONOTSAVECHANGES);
        made.push("rgb16");

        // 4) RGB 32 位
        var d4 = makeDoc(600, 400, DocumentMode.RGB, BitsPerChannelType.THIRTYTWO, "rgb32", false);
        paint(d4, false);
        savePair(d4, "rgb32", 255);
        d4.close(SaveOptions.DONOTSAVECHANGES);
        made.push("rgb32");

        // 5) 灰度 8 位
        var d5 = makeDoc(600, 400, DocumentMode.GRAYSCALE, BitsPerChannelType.EIGHT, "gray8", false);
        var g = new GrayColor(); g.gray = 80;
        d5.selection.selectAll();
        d5.selection.fill(g);
        d5.selection.deselect();
        var gw = d5.width / 4;
        for (var k = 0; k < 4; k++) {
            var rr = d5.pathItems.rectangle(-100, k * gw, gw, 200);
            rr.filled = true;
            var gc = new GrayColor(); gc.gray = k * 30;
            rr.fillColor = gc;
        }
        savePair(d5, "gray8", 255);
        d5.close(SaveOptions.DONOTSAVECHANGES);
        made.push("gray8");

        // 6) 带透明区域的 RGB 8 位（检查 alpha 通道）
        var d6 = makeDoc(600, 400, DocumentMode.RGB, BitsPerChannelType.EIGHT, "alpha8", true);
        var circle = d6.pathItems.ellipse(-380, 100, 200, 200);
        circle.filled = true;
        var oc = new RGBColor(); oc.red = 30; oc.green = 120; oc.blue = 220;
        circle.fillColor = oc;
        savePair(d6, "alpha8", 255);
        d6.close(SaveOptions.DONOTSAVECHANGES);
        made.push("alpha8");

        log("DONE: " + made.join(","));
    } catch (e) {
        log("ERROR: " + e.message + " line " + e.line);
    }

    logFile.close();
})();
