"""独立用 Python 解码 PSD/PSB 合并图像，判断文件里通道 0 到底是 R 还是 B。

这是完全独立的实现（不依赖 psd-tools 的合成逻辑，也不依赖我们的 C++），
用来定位"到底是我们读错了，还是文件本身就这么存"。
"""

import struct
import sys

import numpy as np


def read_header(path):
    d = open(path, "rb").read()
    p = 0
    assert d[0:4] == b"8BPS"
    version = struct.unpack_from(">H", d, 4)[0]
    channels = struct.unpack_from(">H", d, 12)[0]
    height = struct.unpack_from(">I", d, 14)[0]
    width = struct.unpack_from(">I", d, 18)[0]
    depth = struct.unpack_from(">H", d, 22)[0]
    mode = struct.unpack_from(">H", d, 24)[0]
    p = 26
    cm = struct.unpack_from(">I", d, p)[0]
    p += 4 + cm
    ir = struct.unpack_from(">I", d, p)[0]
    p += 4 + ir
    if version == 2:
        lm = struct.unpack_from(">Q", d, p)[0]
        p += 8
    else:
        lm = struct.unpack_from(">I", d, p)[0]
        p += 4
    if lm and lm < 64 * 1024 * 1024 * 1024 and p + lm < len(d):
        p += lm
    return dict(data=d, version=version, channels=channels, width=width,
                height=height, depth=depth, mode=mode, composite_offset=p)


def unpackbits_row(src, dst_len):
    out = bytearray()
    i = 0
    n = len(src)
    while i < n and len(out) < dst_len:
        v = src[i]
        i += 1
        if v < 128:
            cnt = v + 1
            out += src[i:i + cnt]
            i += cnt
        elif v > 128:
            cnt = 257 - v
            out += bytes([src[i]]) * cnt
            i += 1
        # 128 -> noop
    return bytes(out[:dst_len])


def decode(path):
    h = read_header(path)
    d = h["data"]
    w, hh, ch, depth = h["width"], h["height"], h["channels"], h["depth"]
    p = h["composite_offset"]

    bps = depth // 8
    row_bytes = w * bps
    comp = struct.unpack_from(">H", d, p)[0]
    p += 2
    print(f"composite: {w}x{hh} ch={ch} depth={depth} compression={comp} offset={p-2}")

    planes = []
    if comp == 1:
        count_size = 4 if h["version"] == 2 else 2
        n = ch * hh
        fmt = ">I" if count_size == 4 else ">H"
        counts = [struct.unpack_from(fmt, d, p + i * count_size)[0] for i in range(n)]
        p += n * count_size
        print(f"  RLE table: {n} entries x {count_size}B, sum={sum(counts)}")
        for c in range(ch):
            plane = bytearray()
            for y in range(hh):
                cnt = counts[c * hh + y]
                plane += unpackbits_row(d[p:p + cnt], row_bytes)
                p += cnt
            planes.append(bytes(plane))
    elif comp == 0:
        for c in range(ch):
            planes.append(d[p:p + row_bytes * hh])
            p += row_bytes * hh
    else:
        raise SystemExit(f"compression {comp} not handled here")

    return h, planes


def main():
    path = sys.argv[1]
    h, planes = decode(path)
    w, hh, depth = h["width"], h["height"], h["depth"]
    print(f"mode={h['mode']} channels={len(planes)}")

    for i, pl in enumerate(planes):
        if depth == 8:
            arr = np.frombuffer(pl, dtype=np.uint8)
            print(f"  file channel {i}: mean={arr.mean():7.3f} min={arr.min():3d} max={arr.max():3d}")
        elif depth == 16:
            arr = np.frombuffer(pl, dtype=">u2").astype(np.float64) / 257.0
            print(f"  file channel {i}: mean={arr.mean():7.3f}")

    if depth == 8 and len(planes) >= 3:
        comp = np.stack([np.frombuffer(planes[i], dtype=np.uint8)
                         for i in range(3)], axis=1).reshape(hh, w, 3)
        print(f"\n  channel0/1/2 at pixel(0,0) = {comp[0,0]}")
        print(f"  channel0/1/2 at pixel(5,5) = {comp[5,5]}")


if __name__ == "__main__":
    main()
