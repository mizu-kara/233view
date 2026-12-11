// make_multi_ai.jsx — 生成多画板 AI，验证网格拼合
#target illustrator

(function () {
    var outDir = "F:/jiujiview/tests/fixtures/ai";

    function build(name, count, w, h) {
        var doc = app.documents.add(DocumentColorSpace.CMYK, w, h);
        doc.artboards[0].artboardRect = [0, 0, w, -h];
        doc.artboards[0].name = "板 1";
        var i;
        for (i = 1; i < count; i++) {
            var ab = doc.artboards.add([i * (w + 40), 0, i * (w + 40) + w, -h]);
            ab.name = "板 " + (i + 1);
        }
        for (i = 0; i < count; i++) {
            var x = i * (w + 40);
            var rect = doc.pathItems.rectangle(-10, x + 10, w - 20, h - 20);
            rect.filled = true;
            var c = new CMYKColor();
            c.cyan = (i * 37) % 100;
            c.magenta = (i * 53) % 100;
            c.yellow = (i * 71) % 100;
            c.black = 0;
            rect.fillColor = c;
            var t = doc.textFrames.add();
            t.contents = "#" + (i + 1);
            t.position = [x + 24, -34];
            var tc = new CMYKColor();
            tc.cyan = 0; tc.magenta = 0; tc.yellow = 0; tc.black = 100;
            t.textRange.characterAttributes.fillColor = tc;
            t.textRange.characterAttributes.size = 36;
        }
        var opts = new IllustratorSaveOptions();
        opts.pdfCompatible = true;
        opts.embedICCProfile = false;
        doc.saveAs(new File(outDir + "/" + name + ".ai"), opts);
        doc.close(SaveOptions.DONOTSAVECHANGES);
    }

    var out = "";
    try {
        build("boards-4", 4, 240, 160);
        build("boards-6", 6, 240, 160);
        build("boards-3", 3, 240, 160);
        build("boards-mixed", 4, 240, 160);  // 同尺寸，仅用于确认网格
        out = "OK";
    } catch (e) {
        out = "ERR: " + e.message + " @" + e.line;
    }
    out;
})();
