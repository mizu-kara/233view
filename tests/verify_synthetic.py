"""对照合成 PSD 的"期望 sRGB RGBA"验证我们的 C++ 解码结果。

用法: python verify_synthetic.py <psd_dump.exe 路径>
会逐个用例调用 psd_dump --save-composite，然后与 Python 算出的期望值逐像素比对。
"""

import os
import subprocess
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_synthetic_psd import OUT_DIR, W, H, build_cases  # noqa: E402


def main():
    dump_exe = sys.argv[1] if len(sys.argv) > 1 else r"F:\jiujiview\build\psd_dump.exe"
    # 第二参数可指定输出目录：从 build/ 调起 psd_dump 时，tests\_out 和 out\
    # 这两个目录在某些沙箱环境里没有当前用户的写权限（ACL 只有 Users:RX），
    # C++ 端 WIC 建文件会失败而 Python/cmd 反而能写，容易误判成解码坏了。
    tmp_dir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(OUT_DIR, "_out")
    os.makedirs(tmp_dir, exist_ok=True)

    cases = build_cases()
    failures = 0

    print(f"{'用例':<14} {'结果':<6} {'最大误差':>8}  {'不一致像素':>10}")
    print("-" * 52)

    for c in cases:
        png = os.path.join(tmp_dir, c["name"] + ".png")
        if os.path.exists(png):
            os.remove(png)

        r = subprocess.run([dump_exe, c["path"], "--save-composite", png],
                           capture_output=True, text=True, errors="ignore")
        if not os.path.exists(png):
            note = "解码失败"
            for line in (r.stdout or "").splitlines():
                if "composite" in line or "saved" in line:
                    note = line.strip()
            print(f"{c['name']:<14} {'FAIL':<6} {note}")
            failures += 1
            continue

        img = Image.open(png).convert("RGBA")
        if img.size != (W, H):
            print(f"{c['name']:<14} {'FAIL':<6} 尺寸 {img.size} != {(W, H)}")
            failures += 1
            continue

        px = img.load()
        max_err = 0
        bad = 0
        first_bad = None
        for y in range(H):
            for x in range(W):
                exp = c["expected"](x, y)
                got = px[x, y]
                # RGB 允许 ±1 的舍入差异；alpha 要求精确（它是转移的，不该有误差）
                for k in range(3):
                    d = abs(exp[k] - got[k])
                    if d > max_err:
                        max_err = d
                    if d > 1:
                        bad += 1
                        if first_bad is None:
                            first_bad = (x, y, exp, got)
                        break
                else:
                    if abs(exp[3] - got[3]) > 0:
                        bad += 1
                        if first_bad is None:
                            first_bad = (x, y, exp, got)

        ok = bad == 0
        if not ok:
            failures += 1
        print(f"{c['name']:<14} {'PASS' if ok else 'FAIL':<6} {max_err:>8}  {bad:>10}")
        if first_bad:
            x, y, exp, got = first_bad
            print(f"    首个不一致 @({x},{y}) 期望={exp} 实际={got}")

    print("-" * 52)
    print(f"通过 {len(cases) - failures}/{len(cases)}")
    return 0 if failures == 0 else 2


if __name__ == "__main__":
    sys.exit(main())
