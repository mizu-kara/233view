import struct
import sys

path = sys.argv[1]
d = open(path, "rb").read()

i = d.find(b"acsp")
print("acsp found at", i)
if i > 0:
    # ICC 头部从 acsp 往前 36 字节开始
    prof_start = i - 36
    size = struct.unpack(">I", d[prof_start:prof_start + 4])[0]
    print("declared profile size:", size)
    prof = d[prof_start:prof_start + size]
    print("profile head:", prof[:4], "version:", prof[8:12].hex())
    print("data colour space tag (bytes 16-20):", prof[16:20])
    print("PCS tag (bytes 20-24):", prof[20:24])
    print("device class (12-16):", prof[12:16])
    tags = struct.unpack(">I", prof[128:132])[0]
    print("tag count:", tags)
    for t in range(min(tags, 12)):
        off = 132 + t * 12
        sig = prof[off:off + 4]
        toff, tsize = struct.unpack(">II", prof[off + 4:off + 12])
        print(f"  tag {t}: {sig} off={toff} size={tsize}")
