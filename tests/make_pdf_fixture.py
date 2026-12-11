"""生成一个最小但结构完整的 PDF，用于验证 PDF 渲染路径（与 AI 文件结构不同）。"""

import os
import zlib

OUT = r"F:\jiujiview\tests\fixtures\syn\sample.pdf"


def build_pdf():
    # 页面内容：三个色块 + 一条文字（用最基础的操作符）
    content = b"""1 0 0 rg 40 60 120 80 re f
0 1 0 rg 180 60 120 80 re f
0 0 1 rg 320 60 120 80 re f
0 0 0 rg BT /F1 24 Tf 40 200 Td (JiuJiView PDF test) Tj ET
"""
    compressed = zlib.compress(content, 9)

    objs = []
    objs.append(b"<< /Type /Catalog /Pages 2 0 R >>")
    objs.append(b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>")
    objs.append(b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 480 260] "
                b"/Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>")
    objs.append(b"<< /Length " + str(len(compressed)).encode() + b" /Filter /FlateDecode >>\nstream\n"
                + compressed + b"\nendstream")
    objs.append(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")

    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = []
    for i, body in enumerate(objs, start=1):
        offsets.append(len(out))
        out += str(i).encode() + b" 0 obj\n" + body + b"\nendobj\n"

    xref_pos = len(out)
    n = len(objs) + 1
    out += b"xref\n0 " + str(n).encode() + b"\n"
    out += b"0000000000 65535 f \n"
    for off in offsets:
        out += ("%010d 00000 n \n" % off).encode()
    out += b"trailer\n<< /Size " + str(n).encode() + b" /Root 1 0 R >>\nstartxref\n"
    out += str(xref_pos).encode() + b"\n%%EOF\n"

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(out)
    print(f"wrote {OUT} ({len(out):,} bytes)")


if __name__ == "__main__":
    build_pdf()
