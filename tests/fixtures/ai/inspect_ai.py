import glob
import re
import sys

pattern = sys.argv[1] if len(sys.argv) > 1 else "*.ai"

for path in sorted(glob.glob(pattern)):
    data = open(path, "rb").read()
    head = data[:16]
    pages = len(re.findall(rb"/Type\s*/Page[^s]", data))
    counts = re.findall(rb"/Count\s+(\d+)", data)
    boxes = re.findall(rb"/MediaBox\s*\[([^\]]*)\]", data)
    print(f"{path!r:26} size={len(data):>9,} head={head!r}")
    print(f"   /Type/Page={pages}  /Count={counts}")
    print(f"   MediaBox(first 6)={boxes[:6]}")
    print(
        f"   %PDF-={data[:5] == b'%PDF-'}  AI9_PrivateData={b'/AI9_PrivateData' in data}"
        f"  XMP={b'<x:xmpmeta' in data}"
    )
