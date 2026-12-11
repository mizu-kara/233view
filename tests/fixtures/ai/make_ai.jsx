#target illustrator
function makeOne(path, boards) {
  var doc = app.documents.add(DocumentColorSpace.CMYK, 300, 200);
  doc.artboards[0].artboardRect = [0, 0, 300, -200];
  doc.artboards[0].name = "Board1";
  var i;
  for (i = 1; i < boards; i++) {
    var ab = doc.artboards.add([0, 0, 300, -200]);
    ab.name = "Board" + (i + 1);
    ab.artboardRect = [(i * 320), 0, (i * 320) + 300, -200];
  }
  // 画点东西（每块画板一个色块 + 文字）
  for (i = 0; i < boards; i++) {
    var x = i * 320;
    var r = doc.pathItems.rectangle(-20, x + 20, 260, 160);
    r.filled = true;
    var c = new CMYKColor(); c.cyan = 80; c.magenta = 20 + i * 30; c.yellow = 0; c.black = 0;
    r.fillColor = c;
    var t = doc.textFrames.add();
    t.contents = "Board " + (i + 1);
    t.position = [x + 30, -40];
    var tc = new CMYKColor(); tc.cyan = 0; tc.magenta = 0; tc.yellow = 0; tc.black = 100;
    t.textRange.characterAttributes.fillColor = tc;
    t.textRange.characterAttributes.size = 24;
  }
  var opts = new IllustratorSaveOptions();
  opts.pdfCompatible = true;
  opts.embedICCProfile = true;
  var f = new File(path);
  doc.saveAs(f, opts);
  doc.close(SaveOptions.DONOTSAVECHANGES);
}
var out = "";
try {
  makeOne("F:/jiujiview/tests/fixtures/ai/one-artboard.ai", 1);
  makeOne("F:/jiujiview/tests/fixtures/ai/two-artboards.ai", 2);
  out = "OK";
} catch (e) {
  out = "ERR: " + e.message + " @" + e.line;
}
out;
