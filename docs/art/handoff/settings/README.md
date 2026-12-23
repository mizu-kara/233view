# 233VIEW 设置页交接

**2.1.7 归档说明 · 2026-12-22**　[离线画板](index.html) 保留原六分区、深浅两套设计。程序已接入设置窗口，并增加「打开方式」「AI / MCP」和粉色主题。对照[当前八个分区](../../../08-设置页面内容.md)与[美术验收要求](../../../10-设置页美术需求.md)。[DSH 原任务](DSH.md) 和 spec 目录仅供追溯。

| 分区 | 深色 | 浅色 |
| --- | --- | --- |
| 通用 | [深色](figma/01-dark.svg) | [浅色](figma/01-light.svg) |
| 默认程序 | [深色](figma/02-dark.svg) | [浅色](figma/02-light.svg) |
| 百科 | [深色](figma/03-dark.svg) | [浅色](figma/03-light.svg) |
| 缓存 | [深色](figma/04-dark.svg) | [浅色](figma/04-light.svg) |
| 快捷键 | [深色](figma/05-dark.svg) | [浅色](figma/05-light.svg) |
| 关于 | [深色](figma/06-dark.svg) | [浅色](figma/06-light.svg) |

画板为 Figma 导出的 900 × 640 逻辑像素 SVG，保留可搜索文字，打开时字体取决于本机。每张画板的 Figma 节点链接和本地路径见 [frames.json](frames.json)。标题栏是 Windows 系统控件示意，导航 16 px 图标位是占位。用原生控件实现交互，画板用于走查。 [Figma 设置页](https://www.figma.com/design/2dhOQLetskraVaECg8kz3n?node-id=22-26)

## 实现资料

- `spec/07-设置规划.md` 提供设置存储、系统交互和生效时机。
- `spec/08-设置页面内容.md` 提供控件、状态和简体中文文案。
- `spec/09-多语言与文案对照.md` 记录旧翻译方案。当前生成源见 [09](../../../09-多语言与文案对照.md)。
- `spec/10-设置页美术需求.md` 提供尺寸、布局和状态规范。当前 Figma 画板覆盖简体中文；其他语言、异常状态和确认框按规格实现。
- `spec/tokens.json` 为交付时的工程令牌快照。接入时读工程里的 `docs/art/tokens.json` 和生成的 `src/app/ui/tokens.h`。
