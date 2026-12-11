"""解压 .ai 内嵌 PDF 的页面内容流，看占位警告页到底是"文字"还是"轮廓路径"。"""

import re
import sys
import zlib


def streams(data):
    """找出所有 stream ... endstream，能解压的返回解压内容。"""
    out = []
    for m in re.finditer(rb"stream\r?\n", data):
        start = m.end()
        end = data.find(b"endstream", start)
        if end < 0:
            continue
        raw = data[start:end]
        for payload in (raw, raw.rstrip(b"\r\n")):
            try:
                out.append(zlib.decompress(payload))
                break
            except Exception:
                continue
    return out


def analyze(path):
    d = open(path, "rb").read()
    chunks = streams(d)
    print(f"\n=== {path}  ({len(chunks)} 个可解压流) ===")
    for i, c in enumerate(chunks):
        if len(c) < 20:
            continue
        text_ops = len(re.findall(rb"\bTj\b", c))
        hexstr = len(re.findall(rb"<[0-9A-Fa-f]{4,}>", c))
        litstr = len(re.findall(rb"\(([^)]{0,40})\)", c))
        fill_ops = len(re.findall(rb"\bf\*?\b", c))
        re_ops = len(re.findall(rb"\bre\b", c))
        # 可读的 ASCII 片段（如果是直接写英文字面量，这里会命中）
        ascii_hits = [s for s in re.findall(rb"[\x20-\x7e]{6,}", c)
                      if b"PDF" in s or b"Illustrator" in s or b"Compatible" in s]
        if text_ops or re_ops or fill_ops:
            print(f"  流#{i} len={len(c):>7}  Tj={text_ops:<4} 十六进制串={hexstr:<4} "
                  f"字面串={litstr:<4} re={re_ops:<4} f={fill_ops:<4}")
            for h in ascii_hits[:4]:
                print(f"        可读片段: {h[:70]!r}")
        if i > 60:
            break


if __name__ == "__main__":
    for p in (sys.argv[1:] or [r"F:\jiujiview\tests\fixtures\ai\nopdf-4.ai",
                               r"F:\jiujiview\tests\fixtures\ai\boards-4.ai"]):
        analyze(p)
