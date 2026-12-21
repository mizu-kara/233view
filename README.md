# 233VIEW

Windows 上的看图器 + 资源管理器缩略图扩展。
大家饱受2345等流氓软件的困扰，现在我们再也不需要他们了。
我补上系统一直缺的东西：
**`.psd` / `.psb` / `.ai` / `.pdf` / `.eps` / `.svg` 在资源管理器里显示真实缩略图**，
配一个能缩放、能翻页、能看全分辨率的轻量看图器。

## 功能

- **资源管理器缩略图**：PSD/PSB 读 Photoshop 烘好的合并图像（3–130 ms），
  AI 按画板拼总览，PDF 逐页，EPS 解内嵌预览，SVG 离屏渲染——全部 HKCU 注册，零 UAC
- **看图器**：光标锚点缩放（10%–6400%）、拖拽平移、多页/多画板、
  CMYK / 16/32 位、暗色主题、胶片条、五语言界面、独立设置页
- **零依赖分发**：CRT / Qt / pdfium 全部随包，无 VC 运行时要求
- **不联网**：无遥测、无上传，全部本地处理

## 安装

从 [Releases](../../releases) 下载：

- `233View-<版本>-setup.exe` —— 双击安装（用户级，零 UAC，带卸载），设置页“检查更新”也使用这份安装包。
- `233View-<版本>-portable.zip` —— 解压即用；`install.bat` 注册资源管理器缩略图与索引刷新任务，`uninstall.bat` 注销并可选清理用户数据。

发布页同时提供 `manifest.json`，其中包含版本、安装包地址、SHA-256 和更新说明。

> 首次运行时 Windows SmartScreen 可能提示"发布者未知"——本项目暂未做代码签名
> （开源项目常见）。点「更多信息 → 仍要运行」即可；或右键文件 → 属性 → 勾选「解除锁定」。
> 安装程序本身不做任何网络请求。

## 从源码构建

需要 MSVC 2022 Build Tools + Qt 6.8（msvc2022_64）：

```powershell
powershell -File tools\build.ps1           # 编译 + 组装 dist\
powershell tools\make-portable.ps1         # 可选：打便携 zip
powershell tools\make-installer.ps1        # 可选：打安装包（需 Inno Setup 6）
powershell tools\make-release.ps1          # 用最新 dist 产出 setup.exe、便携 zip、manifest.json 与 SHA-256 清单
```

## 文档

完整设计文档在 [`docs/`](docs/README.md)：项目说明、路线图、版本规划、
美术规格、分发配置指南、AI 扩展（MCP）与更新方案。

## 许可

自有代码 [MIT](LICENSE)；第三方组件：Qt（LGPL-3.0，动态链接）、
PDFium（BSD-3-Clause）、miniz（MIT）、ufbx（MIT），全文见程序目录 `licenses\`。
