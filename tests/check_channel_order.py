"""比较我们解出的通道顺序与 psd-tools 的合并图通道顺序。"""

import sys

import numpy as np
from PIL import Image
from psd_tools import PSDImage

psd_path, our_png = sys.argv[1], sys.argv[2]

psd = PSDImage.open(psd_path)
ref = psd.composite().convert("RGB")
ours = Image.open(our_png).convert("RGB")

if ref.size != ours.size:
    ref = ref.resize(ours.size, Image.LANCZOS)

r = np.asarray(ref, dtype=np.int16)
o = np.asarray(ours, dtype=np.int16)

print("通道两两比较（越小越像）:")
for i, name_i in enumerate("RGB"):
    for j, name_j in enumerate("RGB"):
        mae = np.abs(r[:, :, i] - o[:, :, j]).mean()
        flag = "  <-- 匹配" if mae < 2 else ""
        print(f"  ref.{name_i}  vs  ours.{name_j} : MAE={mae:8.3f}{flag}")

print()
# 用 Photoshop 内嵌缩略图做交叉验证：它是最权威的参考
print("整体直方图（各通道均值）:")
print("  ref :", r.reshape(-1, 3).mean(axis=0))
print("  ours:", o.reshape(-1, 3).mean(axis=0))
print("  ours(BGR):", o[:, :, ::-1].reshape(-1, 3).mean(axis=0))
