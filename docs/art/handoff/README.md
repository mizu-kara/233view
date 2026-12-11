# 233View 设计交接

给 dsh 的离线交接包。双击 [index.html](index.html) 即可查看画板和按钮备注，无需登录 Figma。

设置页见 [离线画板](settings/index.html) 和 [DSH 接入任务](settings/DSH.md)。

| 目录 | 内容 |
| --- | --- |
| `figma/` | 从当前 Figma 导出的三张界面画板、按钮备注和文件图标总览，均为 SVG |
| `figma/thumbnail-badges.svg` | 本轮补齐的 19 个缩略图角标，显示 14 / 25 / 67 px 三档 |
| `assets/toolbar/` | 14 个单独的工具栏图标，含新版设置齿轮 |
| `assets/window-controls/` | 最小化、最大化、关闭和最大化后的还原图标 |
| `assets/files/` | 27 个圆角格式图标，按扩展名或格式名命名 |
| `assets/app/` | 黑底黄星 App 图标，SVG 和 Windows 多尺寸 ICO |
| `spec/` | 视觉规格、版本规划、令牌和原项目导出清单 |

## 接程序时

- 画板尺寸为 1280 × 860。基本布局以深色、浅色和首次启动三张画板为准。按钮用途和设计快捷键见按钮备注。
- 工具栏 SVG 为浅色图形，浅色主题需要按当前前景色着色。文件图标沿用各自配色。JPEG 用 JPG，TIF 用 TIFF，HEIF 用 HEIC，ASEPRITE 用 ASE，SAI2 用 SAI。
- 黑底黄星 App 图标已接入新版 exe。工具栏图标与格式图标随此包交付，仍需接入程序。ASE、SAI、FBX 在 V2 规划内。
- 格式图标以本包里的圆角方形实稿为准。原规格里的折角文件轮廓，以及原清单里的 planned 状态属于早期规划。
- 画板和资源是 SVG 导出。Figma 的自动布局、变量和组件关系保存在原始 Figma 设计文件中。
