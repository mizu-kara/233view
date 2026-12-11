"""与 psd-tools 独立实现做逐像素比对，验证我们的合并图像解码是否忠实。

注意：psd-tools 走的是它自己的合成逻辑，与 Photoshop 的合并图可能不完全一致，
所以这里的差异要按"两个独立实现是否趋同"来解读，而不是"谁对谁错"。
"""

import sys

import numpy as np
from PIL import Image
from psd_tools import PSDImage


def main():
    psd_path, our_png = sys.argv[1], sys.argv[2]

    psd = PSDImage.open(psd_path)
    ref = psd.composite()
    if ref is None:
        print("psd-tools could not composite")
        return 1
    ref = ref.convert("RGB")

    ours = Image.open(our_png).convert("RGB")

    print(f"{'psd-tools':>12}: {ref.size[0]}x{ref.size[1]} mode={psd.color_mode} depth={psd.depth}")
    print(f"{'ours':>12}: {ours.size[0]}x{ours.size[1]}")

    if ref.size != ours.size:
        print("!! size mismatch, resizing reference to compare")
        ref = ref.resize(ours.size, Image.LANCZOS)

    a = np.asarray(ours, dtype=np.int16)
    b = np.asarray(ref, dtype=np.int16)
    diff = np.abs(a - b)

    total = diff.size
    print(f"\n--- 像素差异统计（RGB 三通道共 {total} 个样本）---")
    print(f"  完全相同的样本比例 : {(diff == 0).sum() / total * 100:.3f}%")
    print(f"  <=1 的比例         : {(diff <= 1).sum() / total * 100:.3f}%")
    print(f"  <=2 的比例         : {(diff <= 2).sum() / total * 100:.3f}%")
    print(f"  <=8 的比例         : {(diff <= 8).sum() / total * 100:.3f}%")
    print(f"  平均绝对误差       : {diff.mean():.4f}")
    print(f"  最大绝对误差       : {diff.max()}")
    print(f"  每通道 MAE         : R={diff[:,:,0].mean():.4f} G={diff[:,:,1].mean():.4f} B={diff[:,:,2].mean():.4f}")

    # 找出差异最大的区域，帮助定位系统性问题
    per_pixel = diff.max(axis=2)
    bad = np.argwhere(per_pixel > 16)
    print(f"\n  差异 >16 的像素数  : {len(bad):,} / {per_pixel.size:,} "
          f"({len(bad) / per_pixel.size * 100:.4f}%)")
    if len(bad):
        ys, xs = bad[:, 0], bad[:, 1]
        print(f"  这些像素的范围     : x[{xs.min()}..{xs.max()}] y[{ys.min()}..{ys.max()}]")
        y0, x0 = bad[0]
        print(f"  样例  ours={tuple(a[y0, x0])}  psd-tools={tuple(b[y0, x0])} @ ({x0},{y0})")

    return 0


if __name__ == "__main__":
    sys.exit(main())
