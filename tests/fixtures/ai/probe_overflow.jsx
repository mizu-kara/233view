// probe_overflow.jsx — 造一个"内容超出画板"的 AI，并回报画板/内容边界
// 注意：DoJavaScript 只取顶层最后一条语句的值，所以不能用 IIFE 包住
#target illustrator

var doc = app.documents.add(DocumentColorSpace.CMYK, 240, 160);
doc.artboards[0].artboardRect = [0, 0, 240, -160];

var inside = doc.pathItems.rectangle(-20, 20, 120, 80);
inside.filled = true;
var c1 = new CMYKColor(); c1.cyan = 70; c1.magenta = 0; c1.yellow = 10; c1.black = 0;
inside.fillColor = c1;

// 故意伸出画板：右边多 100pt，下边多 40pt
var outside = doc.pathItems.rectangle(-200, 200, 140, 120);
outside.filled = true;
var c2 = new CMYKColor(); c2.cyan = 0; c2.magenta = 80; c2.yellow = 40; c2.black = 0;
outside.fillColor = c2;

var saveOpts = new IllustratorSaveOptions();
saveOpts.pdfCompatible = true;
saveOpts.embedICCProfile = false;
doc.saveAs(new File("F:/jiujiview/tests/fixtures/ai/overflow.ai"), saveOpts);

var ab = doc.artboards[0].artboardRect;
var vb = doc.visibleBounds;
var gb = doc.geometricBounds;
var msg = "artboard=" + ab.join(",") + " | visible=" + vb.join(",") +
          " | geometric=" + gb.join(",") + " | items=" + doc.pageItems.length;

doc.close(SaveOptions.DONOTSAVECHANGES);
msg;
