"""PSD/PSB 结构勘察：独立实现，不依赖 psd-tools，用来验证格式理解是否正确。

用法: python psd_recon.py <file.psd> [--dump-thumb out.jpg]
"""

import struct
import sys

COLOR_MODES = {
    0: "Bitmap", 1: "Grayscale", 2: "Indexed", 3: "RGB", 4: "CMYK",
    7: "Multichannel", 8: "Duotone", 9: "Lab",
}
COMPRESSION = {0: "Raw", 1: "RLE", 2: "ZIP", 3: "ZIP+Prediction"}


class R:
    def __init__(self, data):
        self.d = data
        self.p = 0

    def u16(self):
        v = struct.unpack_from(">H", self.d, self.p)[0]
        self.p += 2
        return v

    def i16(self):
        v = struct.unpack_from(">h", self.d, self.p)[0]
        self.p += 2
        return v

    def u32(self):
        v = struct.unpack_from(">I", self.d, self.p)[0]
        self.p += 4
        return v

    def u64(self):
        v = struct.unpack_from(">Q", self.d, self.p)[0]
        self.p += 8
        return v

    def raw(self, n):
        v = self.d[self.p:self.p + n]
        self.p += n
        return v


def main():
    path = sys.argv[1]
    data = open(path, "rb").read()
    r = R(data)

    sig = r.raw(4)
    version = r.u16()
    r.raw(6)
    channels = r.u16()
    height = r.u32()
    width = r.u32()
    depth = r.u16()
    mode = r.u16()
    is_psb = version == 2

    print(f"file      : {path}  ({len(data):,} bytes)")
    print(f"signature : {sig!r}   version={version} ({'PSB' if is_psb else 'PSD'})")
    print(f"canvas    : {width} x {height} px, {channels} channels, {depth}-bit, "
          f"mode={mode}({COLOR_MODES.get(mode, '?')})")

    cm_len = r.u32()
    r.raw(cm_len)
    print(f"colorModeData: {cm_len} bytes")

    ir_len = r.u32()
    ir_end = r.p + ir_len
    print(f"imageResources: {ir_len} bytes @ {r.p}")
    thumbs = []
    icc = b""
    while r.p < ir_end:
        mark = r.raw(4)
        if mark not in (b"8BIM", b"MeSa", b"AgHg", b"PHUT", b"DCSR"):
            print(f"  !! unknown resource signature {mark!r} @ {r.p - 4}, stop")
            break
        rid = r.u16()
        # Pascal string, padded so that (length byte + string) is even
        name_len = r.raw(1)[0]
        name = r.raw(name_len)
        pad = name_len + 1
        if pad % 2:
            r.raw(1)
        size = r.u32()
        body_start = r.p
        body = data[body_start:body_start + size]
        r.p = body_start + size + (size % 2)
        label = {
            0x0409: "Thumbnail(PS4,1033)",
            0x040C: "Thumbnail(PS5,1036)",
            0x040F: "ICC profile(1039)",
            0x0421: "Version info(1057)",
            0x03ED: "ResolutionInfo(1005)",
            0x0404: "IPTC(1028)",
            0x0418: "Print flags(1048)",
            0x0419: "Color halftoning(1049)",
            0x043A: "XMP(1082)",
            0x0416: "IndexedColorTableCount",
        }.get(rid, "")
        print(f"  resource id=0x{rid:04X} ({rid:5d}) size={size:>8} name={name!r} {label}")
        if rid in (0x0409, 0x040C):
            thumbs.append((rid, body))
        if rid == 0x040F:
            icc = body

    if icc:
        print(f"  -> ICC profile embedded: {len(icc)} bytes")
    else:
        print("  -> no ICC profile embedded")

    if thumbs:
        for rid, body in thumbs:
            # Format(4) W(4) H(4) WidthBytes(4) TotalSize(4) SizeAfterCompression(4)
            # BitsPerPixel(2) Planes(2) = 28 bytes header
            fmt, w, h, rowbytes, total, compressed, bits, planes = struct.unpack_from(
                ">IIIIIIHH", body, 0)
            print(f"  -> thumbnail 0x{rid:04X}: format={fmt} {w}x{h} rowBytes={rowbytes} "
                  f"totalSize={total} compressed={compressed} bitsPerPixel={bits} planes={planes}")
            payload = body[28:28 + (compressed or total)]
            out = f"thumb_{rid:04X}.jpg" if fmt == 1 else f"thumb_{rid:04X}.raw"
            open(out, "wb").write(payload)
            print(f"     extracted -> {out} ({len(payload)} bytes, magic={payload[:4]!r})")
    else:
        print("  -> NO embedded thumbnail")

    lm_len = r.u64() if is_psb else r.u32()
    lm_end = r.p + lm_len
    print(f"layerAndMaskInfo: {lm_len:,} bytes @ {r.p}")
    if lm_len:
        li_len = r.u64() if is_psb else r.u32()
        layer_count = r.i16()
        print(f"  layerInfo: {li_len:,} bytes, layerCount={layer_count} "
              f"(abs={abs(layer_count)}, negative=>首个alpha为透明)")
        r.p = lm_end

    comp = r.u16()
    print(f"imageData: compression={comp}({COMPRESSION.get(comp, '?')}) @ offset {r.p - 2:,}")
    if comp == 1:
        if is_psb:
            counts = struct.unpack_from(f">{channels * height}H", data, r.p)
        else:
            counts = struct.unpack_from(f">{channels * height}H", data, r.p)
        print(f"  RLE row-length table: {len(counts)} entries, "
              f"first={counts[:4]}, total={sum(counts):,} bytes")
        payload_off = r.p + channels * height * 2
        print(f"  RLE payload starts @ {payload_off:,}, "
              f"file remaining = {len(data) - payload_off:,}")


if __name__ == "__main__":
    main()
