"""对比"PDF 兼容"与"非 PDF 兼容"的 .ai 内部 PDF 结构，找出可判定的差异。"""

import re
import sys


def dump(path):
    d = open(path, "rb").read()
    info = {"path": path, "size": len(d)}
    info["head"] = d[:9]
    info["pages"] = len(re.findall(rb"/Type\s*/Page[^s]", d))

    for key in (rb"/Producer", rb"/Creator", rb"/Title", rb"/Subject"):
        m = re.search(key + rb"\s*\(([^)]*)\)", d)
        info[key.decode()] = m.group(1)[:60] if m else None

    for key in (rb"/ArtBox", rb"/TrimBox", rb"/CropBox", rb"/MediaBox"):
        m = re.findall(key + rb"\s*\[([^\]]*)\]", d)
        info[key.decode()] = [x.strip() for x in m[:3]]

    info["XObject"] = len(re.findall(rb"/Subtype\s*/Form", d))
    info["Image"] = len(re.findall(rb"/Subtype\s*/Image", d))
    info["Font"] = len(re.findall(rb"/Type\s*/Font", d))
    info["AIPrivateData"] = len(re.findall(rb"AIPrivateData", d))
    info["stream_len"] = [int(x) for x in re.findall(rb"/Length\s+(\d+)", d)][:8]
    # 内容流里是否有绘制操作（真实的矢量图会有 re/f/Do 等）
    info["has_re_fill"] = bool(re.search(rb"\bre\b[\s\S]{0,40}?\bf\b", d))
    info["has_Tj"] = bool(re.search(rb"\bTj\b", d))
    info["has_Do"] = bool(re.search(rb"\bDo\b", d))
    return info


def main():
    paths = sys.argv[1:] or [
        r"F:\jiujiview\tests\fixtures\ai\boards-4.ai",
        r"F:\jiujiview\tests\fixtures\ai\nopdf-4.ai",
    ]
    dumps = [dump(p) for p in paths]
    keys = list(dumps[0].keys())
    for k in keys:
        if k == "path":
            continue
        row = [str(d.get(k)) for d in dumps]
        print(f"{k:<14} " + "  |  ".join(row))


if __name__ == "__main__":
    main()
