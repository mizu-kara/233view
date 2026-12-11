"""端到端一致性检查（纯 Python，不依赖 psd-tools）。

把我们的全分辨率合并图缩到缩略图尺寸，与文件内嵌缩略图比对。
两者都出自 Photoshop，所以这是独立验证 —— 超大文件（psd-tools 会解析失败）同样适用。
"""

import io
import struct
import sys

import numpy as np
from PIL import Image


def extract_embedded_thumb(path):
    """从 Image Resources 里取 0x040C / 0x0409 缩略图，返回 PIL Image 或 None。"""
    d = open(path, "rb").read()
    if d[0:4] != b"8BPS":
        return None
    p = 26
    cm = struct.unpack_from(">I", d, p)[0]
    p += 4 + cm
    ir_len = struct.unpack_from(">I", d, p)[0]
    p += 4
    end = p + ir_len

    best = None
    while p < end:
        sig = d[p:p + 4]
        if sig not in (b"8BIM", b"MeSa"):
            break
        rid = struct.unpack_from(">H", d, p + 4)[0]
        name_len = d[p + 6]
        q = p + 7 + name_len
        if (name_len + 1) % 2:
            q += 1
        size = struct.unpack_from(">I", d, q)[0]
        body = q + 4
        if rid in (0x040C, 0x0409):
            fmt, w, h, _wb, total, comp, bits, planes = struct.unpack_from(">IIIIIIHH", d, body)
            payload = d[body + 28: body + 28 + (comp if fmt == 1 else total)]
            best = (rid, fmt, w, h, payload)
        p = body + size + (size % 2)

    if not best:
        return None
    rid, fmt, w, h, payload = best
    if fmt == 1:
        return Image.open(io.BytesIO(payload)).convert("RGB")
    # format 0 是原始 RGB
    return Image.frombytes("RGB", (w, h), payload).convert("RGB")


def main():
    psd_path, our_png = sys.argv[1], sys.argv[2]

    thumb = extract_embedded_thumb(psd_path)
    if thumb is None:
        print("no embedded thumbnail to compare against")
        return 1

    ours = Image.open(our_png).convert("RGB")
    print(f"embedded thumb : {thumb.size[0]}x{thumb.size[1]}")
    print(f"our composite  : {ours.size[0]}x{ours.size[1]}")

    a = np.asarray(ours.resize(thumb.size, Image.LANCZOS), dtype=np.float64)
    b = np.asarray(thumb, dtype=np.float64)

    diff = np.abs(a - b)
    print()
    print(f"  平均绝对误差   : {diff.mean():.2f}")
    print(f"  每通道 MAE     : R={diff[:,:,0].mean():.2f} "
          f"G={diff[:,:,1].mean():.2f} B={diff[:,:,2].mean():.2f}")
    print(f"  最大误差       : {diff.max():.0f}")

    corr = np.corrcoef(a.reshape(-1), b.reshape(-1))[0, 1]
    print(f"  相关系数       : {corr:.5f}")
    for i, name in enumerate("RGB"):
        c = np.corrcoef(a[:, :, i].reshape(-1), b[:, :, i].reshape(-1))[0, 1]
        print(f"    {name} 通道相关 : {c:.5f}")

    ok = corr > 0.95 and diff.mean() < 12
    print()
    print("  结论:", "通过" if ok else "不通过")
    return 0 if ok else 2


if __name__ == "__main__":
    sys.exit(main())
