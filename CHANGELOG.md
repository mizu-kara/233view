# 更新日志（CHANGELOG）

格式参考 Keep a Changelog；版本号遵循 05-版本规划 §0。

## 1.0.0-alpha.1（2026-12-12，首测修复）

第一轮测试反馈修复。

### 修复

- **工具栏部分按钮点击失效**：`WM_NCHITTEST` 里拿物理像素坐标直接比
  Qt 逻辑像素控件矩形，显示缩放 ≠100% 的机器整排错位，落点在按钮上
  也被当成拖窗口（HTCAPTION）。现在统一按 `devicePixelRatioF` 换算成
  逻辑坐标再判定。
- **拿不到日志 / "打开日志"打开的不是日志文件夹**：日志写入路径用
  `LOCALAPPDATA` 环境变量算，设置页用 `QStandardPaths` 算，两处来源
  在环境变量异常的启动环境下分叉——日志写到了 A，设置页打开的是 B
  （空目录）。现在两边统一走 `log::Dir()` 单一来源；日志主目录写不了
  退到 `%TEMP%` 时，设置页显示/打开的也跟着指向实际目录。
- **日志文件夹不存在时"打开"按钮静默失败**：目录在首条日志写出前并不
  存在，`QDesktopServices` 打开不存在的目录直接失败且无提示。打开前
  现在会先补建目录。

## 1.0.0-alpha（2026-12-12）

首个公开构建（Release：v1.0.0-alpha，prerelease）。

### 新增

- 资源管理器缩略图：PSD / PSB / AI / PDF / EPS / SVG——HKCU 注册，零 UAC
- AI 多画板网格拼合、未勾「PDF 兼容」的 AI 兜底转换、画板外内容提示
- 看图器：光标锚点缩放（10%–6400%）、拖拽平移、多页 / 多画板总览、
  CMYK / 16/32 位、暗色主题、胶片条、五语言界面、独立设置页
- 解码器插件化（psd / pdf / svg），逐像素验收 + 降级验证
- 分发：CRT 运行时自包含、便携 zip（install / uninstall.bat）、
  Inno 安装包（用户级零 UAC、ShowTypeOverlay 原值还原）、GitHub Releases

### 关于页（本轮）

- 新增「获取新版本」按钮（打开 GitHub Releases，程序零联网）
- 新增「鸣谢 Cindy」
- 移除邮箱行（公开仓库不留个人信息）
- 品牌信息配置化（branding.ini，分发前手动调整）

### 约束

- 不联网：全部本地处理，无遥测、无上传
- 不改文件关联：双击仍由 Photoshop / Illustrator 打开
