# refs/ — 美术对照素材

放在这里的都是**给人看的对照图**，不参与构建、不进 `resources/`。

| 子路径 | 内容 | 来源 |
|---|---|---|
| `badge_M_<fmt>.png` / `badge_L_<fmt>.png` / `badge_XL_<fmt>.png` | 角标三档参考图（`<fmt>` = ps / ai / pdf / eps / svg / ase / sai / fbx） | Figma `Thumbnails & Badges` 页 |
| `badge_on_<case>.png` | 角标贴真实缩略图的实测图（case = dark-photo / light-doc / lineart / lowcontrast） | 同上 |
| `screen_xx_<theme>_<state>.png` | 界面导出图，按 [`06-美术需求.md`](../../06-美术需求.md) §5 编号命名 | Figma `_Export` 页 |

命名与 `asset-manifest.csv` 的 `export_name` 逐字一致；对不上就是漏登记。

用途只有一个：**Figma 与实机 1:1 对照**。工程侧出 100% / 150% / 200% 截图后，和这里的图并排放，肉眼过一遍。
