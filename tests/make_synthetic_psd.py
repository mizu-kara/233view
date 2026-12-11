"""生成像素值完全已知的合成 PSD，并同时算出"期望的 sRGB RGBA"。

为什么不用 Photoshop 生成：Photoshop 2027 的 COM 接口与命令行脚本入口都不可用。
而"已知输入 → 期望输出"的合成文件反而是更强的验证：
不依赖任何第三方实现，也不存在"两个实现一起出错"的可能。

覆盖：RGB8 的 RLE/Raw/ZIP/ZIP+预测、CMYK8、RGB16、RGB32浮点、灰度、Indexed、RGBA
"""

import json
import os
import struct
import zlib

OUT_DIR = r"F:\jiujiview\tests\fixtures\syn"
W, H = 8, 4


# ------------------------------------------------------------------ 编码

def packbits_encode(data):
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        run = 1
        while i + run < n and data[i + run] == data[i] and run < 128:
            run += 1
        if run >= 2:
            out.append(257 - run)
            out.append(data[i])
            i += run
        else:
            start = i
            i += 1
            while i < n and i - start < 128:
                if i + 1 < n and data[i] == data[i + 1]:
                    break
                i += 1
            count = i - start
            out.append(count - 1)
            out += data[start:i]
    return bytes(out)


def write_psd(path, width, height, channels, depth, mode, planes, palette=None,
              compression=1):
    body = b"8BPS" + struct.pack(">H", 1) + b"\x00" * 6
    body += struct.pack(">H", channels)
    body += struct.pack(">I", height)
    body += struct.pack(">I", width)
    body += struct.pack(">H", depth)
    body += struct.pack(">H", mode)

    cmd = palette if palette is not None else b""
    body += struct.pack(">I", len(cmd)) + cmd
    body += struct.pack(">I", 0)          # 无图像资源：本次只验证合并图
    body += struct.pack(">I", 0)          # 无图层
    body += struct.pack(">H", compression)

    if compression == 1:
        counts, payload = [], bytearray()
        for ch in range(channels):
            for y in range(height):
                enc = packbits_encode(planes[ch][y])
                counts.append(len(enc))
                payload += enc
        for c in counts:
            body += struct.pack(">H", c)
        body += payload
    elif compression == 0:
        for ch in range(channels):
            for y in range(height):
                body += planes[ch][y]
    elif compression in (2, 3):
        for ch in range(channels):
            flat = b"".join(planes[ch])
            if compression == 3:
                bps = depth // 8
                pred = bytearray(flat)
                row_bytes = width * bps
                for y in range(height):
                    base = y * row_bytes
                    for x in range(row_bytes - 1, bps - 1, -1):
                        pred[base + x] = (flat[base + x] - flat[base + x - bps]) & 0xFF
                flat = bytes(pred)
            body += zlib.compress(flat, 9)
    else:
        raise ValueError("unsupported compression")

    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(body)


# ------------------------------------------------------------------ 期望值

def cmyk_naive(c, m, y, k):
    kk = 1.0 - k / 255.0
    return (max(0, min(255, int((1.0 - c / 255.0) * kk * 255.0 + 0.5))),
            max(0, min(255, int((1.0 - m / 255.0) * kk * 255.0 + 0.5))),
            max(0, min(255, int((1.0 - y / 255.0) * kk * 255.0 + 0.5))))


def f32_to_8(f):
    if f != f:
        f = 0.0
    f = max(0.0, min(1.0, f))
    return (int(f * 65535.0 + 0.5) >> 8) & 0xFF


# ------------------------------------------------------------------ 用例

def make_rows(fn):
    return [bytes(fn(x, y) & 0xFF for x in range(W)) for y in range(H)]


def build_cases():
    """返回 [(name, path, planes, channels, depth, mode, comp, palette, expected_fn)]"""
    cases = []

    rgb_rows = [make_rows(lambda x, y, c=c: x * 32 + y * 64 + c * 11) for c in range(3)]

    def exp_rgb(x, y):
        return (rgb_rows[0][y][x], rgb_rows[1][y][x], rgb_rows[2][y][x], 255)

    for comp, name in [(1, "rgb8_rle"), (0, "rgb8_raw"), (2, "rgb8_zip"), (3, "rgb8_zippred")]:
        cases.append(dict(name=name, path=f"{OUT_DIR}\\{name}.psd", planes=rgb_rows,
                          channels=3, depth=8, mode=3, comp=comp, palette=None,
                          expected=exp_rgb))

    # CMYK
    cmyk_rows = [make_rows(lambda x, y, c=c: x * 24 + y * 48 + c * 17) for c in range(4)]

    def exp_cmyk(x, y):
        c, m, yy, k = (cmyk_rows[i][y][x] for i in range(4))
        r, g, b = cmyk_naive(c, m, yy, k)
        return (r, g, b, 255)

    cases.append(dict(name="cmyk8", path=f"{OUT_DIR}\\cmyk8.psd", planes=cmyk_rows,
                      channels=4, depth=8, mode=4, comp=1, palette=None, expected=exp_cmyk))

    # RGB 16 位
    vals16 = [[[((x * 7000 + y * 9000 + c * 1234) % 65536) for x in range(W)]
               for y in range(H)] for c in range(3)]
    rows16 = [[b"".join(struct.pack(">H", vals16[c][y][x]) for x in range(W))
               for y in range(H)] for c in range(3)]

    def exp_rgb16(x, y):
        return tuple((vals16[c][y][x] >> 8) & 0xFF for c in range(3)) + (255,)

    cases.append(dict(name="rgb16", path=f"{OUT_DIR}\\rgb16.psd", planes=rows16,
                      channels=3, depth=16, mode=3, comp=1, palette=None, expected=exp_rgb16))

    # RGB 32 位浮点
    vals32 = [[[((x + y * W) % 16) / 15.0 for x in range(W)] for y in range(H)]
              for c in range(3)]
    rows32 = [[b"".join(struct.pack(">f", vals32[c][y][x]) for x in range(W))
               for y in range(H)] for c in range(3)]

    def exp_rgb32(x, y):
        return tuple(f32_to_8(vals32[c][y][x]) for c in range(3)) + (255,)

    cases.append(dict(name="rgb32", path=f"{OUT_DIR}\\rgb32.psd", planes=rows32,
                      channels=3, depth=32, mode=3, comp=1, palette=None, expected=exp_rgb32))

    # 灰度
    gray_rows = [make_rows(lambda x, y: x * 30 + y * 20)]

    def exp_gray(x, y):
        g = gray_rows[0][y][x]
        return (g, g, g, 255)

    cases.append(dict(name="gray8", path=f"{OUT_DIR}\\gray8.psd", planes=gray_rows,
                      channels=1, depth=8, mode=1, comp=1, palette=None, expected=exp_gray))

    # Indexed
    colors = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (17, 34, 51)]
    palette = bytearray(768)
    for i, (r, g, b) in enumerate(colors):
        palette[i * 3:i * 3 + 3] = bytes((r, g, b))
    idx_rows = [make_rows(lambda x, y: (x + y) % 4)]

    def exp_indexed(x, y):
        r, g, b = colors[idx_rows[0][y][x]]
        return (r, g, b, 255)

    cases.append(dict(name="indexed8", path=f"{OUT_DIR}\\indexed8.psd", planes=idx_rows,
                      channels=1, depth=8, mode=2, comp=1, palette=bytes(palette),
                      expected=exp_indexed))

    # RGBA（带透明）
    alpha_rows = [bytes(255 if (x + y) % 3 else 0 for x in range(W)) for y in range(H)]

    def exp_rgba(x, y):
        r = rgb_rows[0][y][x]
        g = rgb_rows[1][y][x]
        b = rgb_rows[2][y][x]
        return (r, g, b, alpha_rows[y][x])

    cases.append(dict(name="rgba8", path=f"{OUT_DIR}\\rgba8.psd", planes=rgb_rows + [alpha_rows],
                      channels=4, depth=8, mode=3, comp=1, palette=None, expected=exp_rgba))

    return cases


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    cases = build_cases()
    manifest = []
    for c in cases:
        write_psd(c["path"], W, H, c["channels"], c["depth"], c["mode"], c["planes"],
                  palette=c["palette"], compression=c["comp"])
        size = os.path.getsize(c["path"])
        print(f"{c['name']:14} {size:>7,} bytes  depth={c['depth']} mode={c['mode']} comp={c['comp']}")
        manifest.append({"name": c["name"], "path": c["path"], "width": W, "height": H})
    with open(os.path.join(OUT_DIR, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump({"width": W, "height": H, "cases": manifest}, f, ensure_ascii=False, indent=2)
    print(f"\n{len(cases)} cases written to {OUT_DIR}")


if __name__ == "__main__":
    main()
