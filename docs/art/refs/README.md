# refs/ — 美术对照素材

**2026-12-22 · v2.1.7**　此目录目前只有说明，以下为预期参考图命名。原始画板和图标见[离线交接](../handoff/README.md)，实际使用的资源见 [resources](../../../resources/)。

[资源清单](../asset-manifest.csv) 中 `present` 表示已找到文件，尚需另验加载和外观。`superseded` 表示早期分尺寸 App PNG 方案已由 SVG 和多尺寸 ICO 取代。`reference_pending` 为未放入本目录的参考图或模板。原画板导出尺寸可能与界面绘制尺寸不同。

| 子路径 | 内容 | 来源 |
|---|---|---|
| `badge_M_<fmt>.png` / `badge_L_<fmt>.png` / `badge_XL_<fmt>.png` | 角标三档参考图（`<fmt>` = ps / ai / pdf / eps / svg / ase / sai / fbx） | Figma `Thumbnails & Badges` 页 |
| `badge_on_<case>.png` | 角标贴真实缩略图的实测图（case = dark-photo / light-doc / lineart / lowcontrast） | 同上 |
| `screen_xx_<theme>_<state>.png` | 界面导出图，按 [`06-美术需求.md`](../../06-美术需求.md) §5 编号命名 | Figma `_Export` 页 |

导出时核对清单的 `export_name` 和 `target_path`，按格式替换占位符。

用途只有一个：**Figma 与实机 1:1 对照**。工程侧出 100% / 150% / 200% 截图后，和这里的图并排放，肉眼过一遍。
