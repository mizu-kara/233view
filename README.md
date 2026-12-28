# 233VIEW

Windows x64 看图器和资源管理器缩略图扩展。可直接浏览设计稿、多页 PDF、常用图片和静态 3D 模型。

**当前稳定版 [v2.2.0](https://github.com/mizu-kara/233view/releases/tag/v2.2.0)** · [更新日志](CHANGELOG.md) · [项目进度](docs/02-项目进度.md) · [全部文档](docs/README.md)

从 2.1.7 更新时，若旧版弹窗标题仍显示「[版本号]」，请看更新说明第一行的「233VIEW 2.2.0」。安装新版后再次检查，会同时显示本机和最新发布版本。新用户可先看[新手百科](wiki/index.html)。

**2.3.0 更新** 感谢 [LightAH](https://github.com/lightah200609-afk) 贡献缩略图格式横幅、缓存刷新、大文件按需读取和 3D 拖动修复。

**2.2.0 正式版** 增加同文件窗口复用、回收站删除及单张 PNG / JPG 导出。影响范围和尺寸限制见[看图操作](docs/12-截图与导出规格.md)。

## 安装与使用

从 [GitHub Releases](https://github.com/mizu-kara/233view/releases/latest) 选择一种方式。

| 下载项 | 使用方法 |
|---|---|
| `233View-<版本>-setup.exe` | 按当前 Windows 用户安装，含卸载器。含 3D 缩略图。 |
| `233View-<版本>-portable.zip` | 完整解压后运行 `233View.exe`。可选运行 `install.bat` 注册缩略图，移动目录前先运行 `uninstall.bat`。 |
| `manifest.json` | 软件检查更新时读取，用户无需手动下载。 |

看图器、Qt、VC 运行库、PDFium 和解码插件随包分发。请保持目录结构完整。系统未提供的部分位图编解码器仍会影响兼容性。

## 可以做什么

- **设计文件**。PSD / PSB 优先读取合并图像。AI 需要 PDF 兼容数据，支持多画板总览。多页 PDF、TIFF 和 AI 可用 ↑ / ↓ 或 PgUp / PgDn 翻页，左下角显示提示，按 0 返回 AI 总览，EPS 依赖内嵌预览，SVG 由随包助手渲染。
- **图片浏览**。支持缩放、旋转、全屏、GIF 播放和胶片条。大目录后台列举文件，优先载入可见缩略图。按 `Ctrl+E` 用已配置的编辑器打开文件。
- **静态 3D 预览**。支持 FBX、GLB、glTF、OBJ、STL。可拖动旋转、滚轮调整距离。外部贴图和部分缩略图依赖原文件路径。只有动作的 FBX 可借用匹配的同名基础模型进行静态预览。
- **资源管理器**。顶部格式横幅跟随文件后缀，匿名流按内容判断。打开文件时优先按实际内容解码。Windows 可能沿用旧缓存。2.2.0 两种发行包的注册清单均为 23 项，见[项目说明](docs/01-项目说明.md)。
- **设置和 AI 客户端**。按 `Ctrl+,` 打开设置，提供五种语言、跟随系统或深色、浅色、粉色主题。内置 [MCP 服务](docs/15-MCP接入指南.md) 有十个工具，可读取图片并在确认后修改限定设置。

本地看图和随包百科可离线使用。主动检查更新和打开外部链接会联网。使用 MCP 时，接入的客户端可以取得图片和元数据，数据后续处理取决于该客户端。日志可能包含本地文件路径。

## 本地输出

- `build/test-output/` 存放合成 PSD 测试结果，`out/screenshots/` 存放截图。截图脚本仍支持 `-OutPath`。
- `dist/` 用于本地运行，`release/` 按版本和日期保留完整交付包。发布脚本读取 `out/` 根目录的安装包、便携包和更新清单。

## 从源码构建

本次验证使用 VS 2022 Build Tools、Windows SDK、CMake、Ninja、Qt 6.8.3 MSVC x64。制作安装版另需 Inno Setup 6。构建脚本保留运行中的进程。若目标文件被占用，请关闭对应程序后再构建。打包前自动核对版本、运行库与构建产物，并运行 CTest。

```powershell
powershell -File tools\build.ps1 -QtDir "F:\tools\Qt\6.8.3\msvc2022_64"
ctest --test-dir build --output-on-failure
# 以下两项额外回归需要 Python 和 Pillow
python tests/verify_synthetic.py
python tests/viewer_smoke.py
powershell -File tools\make-release.ps1
```

将 Qt 路径换成本机安装目录。详见[项目规范](docs/03-项目规范.md)和[分发指南](docs/14-分发配置指南.md)。

## 许可

自有代码使用 [MIT](LICENSE)。Qt、PDFium、miniz、ufbx 等第三方组件的许可见分发目录中的 `licenses\`。
