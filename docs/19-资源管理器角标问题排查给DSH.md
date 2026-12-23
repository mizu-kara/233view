# 233VIEW 资源管理器与应用图标排查

## 2.1.8 角标排查顺序 · 2026-12-23

| 看到的现象 | 先核对什么 |
|---|---|
| 普通图片显示意外的格式名 | 显示完整扩展名，核对文件内容与流名称。2.1.6 起解码与角标分离。2.1.7 进一步修复原生位图被插件误认、数据不足和 WIC 回退 |
| 同一文件在大视图中角标偏大或消失 | 以实际绘制图像短边计算，低于 40 px 跳过。样式与例外见 [角标说明](art/badge-requests.md) |
| 应用图标出现 PNG 字样 | 对照 [索引脚本](../tools/index-package-logos.ps1) 和 [匹配实现](../src/thumb/thumb_provider.cpp)。至多 1 MiB 的 PNG 按完整 SHA-256 匹配。逐字节相同的副本也会豁免 |
| 标签上还有程序小图标 | 检查 Windows 的 `ShowTypeOverlay`。这项影响当前用户所有类型，操作前记录原值 |
| 升级后只有旧文件显示错误 | 用新路径和直接加载的 DLL 作对照，再核对旧宿主与缓存迁移标记。避免默认清空全系统缓存 |

### 索引与升级

[安装器](../installer/233view.iss) 在符合升级条件且缺少 v3 标记时安排一次旧缓存迁移，涉及 thumbcache、iconcache 和 Explorer 重启。检查 `%LOCALAPPDATA%\233View\cache-migration-package-icon-badge-v3.done` 及 `233View Package Logo Index` 计划任务。索引文件为 `package-logos.sha256`。

2.1.7 本机升级时首次索引返回 1，单独重跑后成功。旧安装日志没有异常正文。此次从相同工作环境启动隐藏的 Windows PowerShell，旧脚本两次复现找不到 `Get-FileHash`。2.1.8 改为直接计算文件流摘要，每次使用独立临时文件，替换被占用时有限重试。两次并发运行均成功，输出与原来的 2,565 条记录一致。安装包和便携包均排除构建机自己的摘要文件。

### 最小验证

```powershell
ctest --test-dir build --output-on-failure
Get-ScheduledTask -TaskName '233View Package Logo Index'
powershell -File tools\verify-thumb.ps1 -Path "C:\Samples\sample.png" -Save "preview.png"
```

替换为真实样本路径。分别检查小图、透明图、错后缀、匿名流、已索引 Logo 和一张未索引 PNG，再在资源管理器列表、详情和副屏任务栏实看。自动化通过不能代替实际桌面验收。

详见 [02-项目进度](02-项目进度.md)。

---

<details>
<summary>2.0.8 至 2.1.3 历史复现与处置（保留原编号和当时判断，展开查看）</summary>

> 本文 2026-12-18 至 2026-12-21 中段的“待验收/未交付”段落是排障过程记录，已被 2.1.3 最终实现取代；最终修复与验证见文末“2026-12-21：2.1.3 发布包修复与验收”。

2026-12-14 已在本机部署并目测通过。原症状为副屏任务栏 Slack 和 ChatGPT 图标右下角各有一块绿色 PNG 文字，其他同排图标正常。

## 复现与修复

通过应用清单定位 SlackAppList.png 与 Square44x44Logo.png。旧版用 tools/verify-thumb.ps1 请求两者都出现 PNG 标签。只按路径过滤时仍复现。最终修复对完整 PNG 字节与 AppX 包徽标 SHA-256 索引精确比较；Explorer 实际匿名流不提供可用路径，因此最终判定不再依赖路径。

`tools/index-package-logos.ps1` 从 AppX manifest Logo 与注册 DefaultIcon 的 ms-resource PNG 资源收集摘要，在 DLL 旁生成 `package-logos.sha256`。2026-12-21 在当前账号实测得到 2529 个唯一摘要，Notepad 的 `txtfile.targetsize-16/20/24/32/40/48/64/256.png` 八个文件全部命中；超过 1 MiB 的图标不参与匹配。摘要命中即豁免，因此与包徽标字节完全相同的用户副本也会免标；普通内容不同的 PNG 仍加角标。旧版缩略图缓存迁移使用稳定一次性 marker；失败保留旧状态并可重试。

## 实测

- 强制重新生成 54 个变体的 96 和 256 档缩略图。两张主图返回 44 和 88 像素原图，无标签。普通 barbara.png 仍显示 PNG。图标原样副本也免标。
- 仅更新缩略图后副屏仍显示旧图。临时关闭再恢复副屏任务栏后，现场确认两个标签均消失，原始多屏设置已还原。未重启 Explorer。重登录、其他设备和全新安装尚未验收。

## 已处理，不重复开发

| 项目 | 当前依据与边界 |
| --- | --- |
| 角标大小和长文字 | 三条成功路径已统一走 FinalizeThumbnail。方形画布按请求档位合成，主体高度按 cx × 0.25 四舍五入并限制在 16–48 px，cx 小于 40 跳过。长标签加宽，放不下隐藏。保留回归测试。 |
| ICO | DLL 自注册、插件扩展名过滤、绘制入口及样式表已处理。安装器、脚本和 DLL 已加入注册归属检查。无需重复删除 ICO 支持。 |
| MP3 字样 | 按 CHANGELOG.md 2.0.8 的既有排查记录，本机网易云音乐 format.ico,0 经 ExtractAssociatedIcon 可直接得到带 MP3 字样的关联图标。此前也查到 MP3 缩略图处理器为 shell32.dll。此案例已解释，不外推到其他音频或本次 PNG 标签。 |

## 2026-12-18：PNG 关联图标误加角标（Notepad TXT）

新建 `新建 文本文档.txt` 后立即显示绿色 `PNG` 胶囊，文件为 0 字节且没有可复用的旧缩略图，故不是陈旧缓存，也不是 TXT 默认图标资源本身固有的 PNG 标签。本机 `.txt` 的 UserChoice 指向 Windows Notepad AppX，DefaultIcon 指向 `Files/Assets/txtfile.png`。233View 注册了 `.png` 的缩略图处理器，Explorer 对该 PNG 图标资源的请求进入 `ReturnFromWic`，然后依据文件头得到 `PNG`，走 `FinalizeThumbnail`，把胶囊画进返回位图。

旧豁免 `IsPackagePng` 只凭 `\\WindowsApps\\<package>` 路径判定包图标，范围过宽；旧逻辑又以“小尺寸”推测 Shell 图标角色。中途曾尝试同时要求 WindowsApps 路径和摘要，但 Shell 实际走匿名 `IStream`，导致修复在真实 Shell 管线中不生效。最终实现以完整文件 SHA-256 命中已安装包徽标索引为准，不再按路径、尺寸或 STAT 名称猜测。代价是字节完全相同的用户副本也会免标；普通图片不受影响。旧缓存清理只针对 `thumbcache_*.db`，不清理 `iconcache_*.db`，也不更改用户文件关联。

| 症状 | 根因/结论 | 范围 |
| --- | --- | --- |
| 新建 TXT 图标出现 PNG 胶囊 | AppX 的 TXT `DefaultIcon` 是 PNG 资源；Shell 请求 PNG 缩略图时进入 233View `.png` handler，WIC 成功后 `FinalizeThumbnail` 加了 PNG badge。属于 233View 误处理应用图标，不是 Windows 原始图标自带标签。 | 由包徽标精确摘要豁免修复；保留普通 PNG badge。 |
| 文件名 `.png`、内容/日志识别为 SVG | 记录证明内容/扩展名存在不一致；旧插件选择按扩展名优先，WIC 角标路径也按后缀优先，故可能选错处理器并显示 PNG。 | 插件探测优先采用文件内容识别；解码器路径使用真实 format，WIC 使用完整文件头优先。仍需构建并用误后缀样例回归。 |
| WAV 显示 PNG 字样 | WAV 不在 233View handler 注册范围；本机 `.wav` UserChoice 为 PotPlayer，扩展名 DefaultIcon 也指向 PotPlayer 图标资源。需以具体截图和 Shell 缩略图提供器输出区分关联图标与缓存。 | 不纳入 PNG-handler 修复，不改写 WAV 文件关联。 |

## 验收状态（本次代码变更）

- 已增加 CTest 单测源码，检查完整摘要精确命中、近似 PNG、不完整索引、超大流和摘要子串；项目构建目标已配置，但本机当前构建进程多次挂起在 MSVC/Ninja 调用，测试尚未执行。
- Inno Setup 编译器可定位；执行脚本时写 `out\233View-2.1.3-setup.e32.tmp` 返回系统拒绝访问，安装包未生成。
- `Get-AppxPackage -PackageTypeFilter Main` 在当前执行上下文返回 `UnauthorizedAccessException`，新的资源索引脚本尚无本机有效输出；需在能枚举当前用户 AppX 的上下文重新生成并确认索引包含 Notepad `txtfile.png`。
- 因此本记录中的原因分析有本机现场证据支撑，源代码修改已提交到工作区；构建、安装包与 Explorer 现场复验尚未验收。

### 2026-12-18 后续实现核对

- 历史检查曾要求 WindowsApps PNG 路径证据和 SHA-256 精确匹配同时成立；该严格条件已被 2026-12-21 的真实 Shell 集成测试推翻，最终仅以完整摘要命中豁免包徽标，超过 1 MiB 的数据不进入匹配。
- MSVC 编译并执行 `thumb_package_logo_match_test` 成功，输出 `PASS: exact logo exempt; ordinary PNG and SVG labeled`；`thumb_provider.cpp` 独立编译成功，保留 `ExtensionLabel` 既有 wchar_t→char warning。完整 Ninja/CTest 构建仍在当前环境启动阶段挂起。
- PowerShell parser 对 package-index、cache migration、register-thumb 三脚本检查通过；本机 AppX 索引覆盖仍待具备枚举权限的会话确认。
- Inno `.iss` 经 ISCC 6.7.3 编译成功，最终检查产物为 `build/iss-check-verified/233View-2.1.2-setup.exe`；安装器实际 GUI 安装/卸载现场矩阵以及 Explorer 展示回归仍待执行。

### 第二轮实现核验

- 第二轮曾要求 WindowsApps PNG 路径与精确摘要同时成立，匿名流不豁免；最终修复已取消路径条件。
- `thumb_provider.cpp` 已通过 MSVC 19.44 单体编译（有现存扩展名宽字符转窄字符 warning）；摘要测试重新编译运行通过。Inno 安装脚本最新修改通过 ISCC 编译。
- 缓存迁移采用稳定的 `package-icon-badge-v1` marker，先清理 `thumbcache_*.db`，确认成功后写本地 marker；HKCU 镜像写入失败时保留本地 marker。便携流程用隔离临时目录模拟验证：首次安装仅记录 build、同 build 不迁移、旧 build 迁移失败保留旧状态、成功后记录稳定 marker、后续 build 不重复迁移。便携卸载仅在注销成功后清状态；注销失败时保留状态与数据，并阻止删除程序目录，防止残留指向缺失 DLL 的注册项。Inno 卸载保留数据为默认，交互卸载询问用户，silent uninstall 保留。
- CTest、PowerShell AST、Inno ISCC 6.7.3 编译和 `git diff --check` 已通过；当时检查产物为 `build/iss-check-verified/233View-2.1.2-setup.exe`（后续复核发现其中的二进制是旧文件，见下节）。安装器实际 GUI 安装/卸载、AppX 枚举和 Explorer 展示回归仍未实测。

### 2026-12-21 对交付包的复核

- 复核发现此前仅编译了安装器和独立测试程序；`dist\233View.exe`、`dist\233View.Thumb.dll` 仍是 12 月 16 日的旧文件，修改于 12 月 18 日的新阈值/路径逻辑没有进入该安装包。`out\233View-2.1.2-setup.exe` 也是旧产物。因此前述“当前输出包”只能证明安装脚本可编译，不能当作角标修复的发布包。
- 当前执行上下文的 `Get-AppxPackage` 仍返回拒绝访问，但 `HKCU\Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages` 中可枚举当前用户包及 `PackageRootFolder`。索引脚本增加从该注册位置读取 `AppxManifest.xml` 的回退，以及从 AppX ProgID 的 `DefaultIcon` / `shell\open\command` 定位图标。Notepad 的 `ms-resource://.../Files/Assets/txtfile.png` 实际对应包根下 `Assets\txtfile*.png`，不是字面路径 `Files\Assets`；脚本已改为解析 MRT 资源族。Windows PowerShell 5.1 实测退出码 0，生成 2529 个唯一摘要，Notepad 的 `txtfile.targetsize-{16,20,24,32,40,48,64,256}.png` 八个摘要全部命中。
- 用 MSVC 19.44.35230 手工重编译最新 `decoder_registry.cpp`、`thumb_provider.cpp` 并重链接 `233View.exe`、`233View.Thumb.dll`，同步到 `dist`。移除包图标豁免的 `cx<=128` 和路径限制。
- 第一版仅按路径+摘要的 DLL 经直接 COM 文件路径调用验证通过，但装到真实注册后通过 `IShellItemImageFactory` 请求 Notepad 包内 PNG，输出仍有 PNG 角标，证明真实 Shell 匿名流拿不到路径。随后改为完整 SHA-256 命中即可豁免，不依赖路径。最终通过已安装注册的 Shell 管线实测：Notepad `txtfile.targetsize-48.png` 在 96、256 档角标主色像素数均为 0；字节完全相同的普通目录副本也为 0；普通不同内容的 128×96 PNG 在 96、256 档分别有 62、368 个角标主色像素。字节级副本无法与包内原件区分，这是有意接受的行为边界。
- 可用交付位置为 `release\233View-2.1.2-20261221\233View-2.1.2-portable.zip`。ZIP 最终解包后的 EXE、DLL、索引摘要与 `dist`、本机已部署文件一致。重新编译的 Inno 安装器未通过安装验证，已移到 `build\installer-diagnosis\`，不放在交付目录。

### 2026-12-21 安装失败定位与本机直接部署

- 实际运行新版 Inno 安装器，退出码 5；日志明确失败位置不是临时目录，而是向 `%LOCALAPPDATA%\Programs\233View\unins000.exe` 写入时“尝试在目标目录创建文件时出错：拒绝访问”。备份并迁走旧 `unins000.exe/.dat` 后，安装器仍在对其他目标文件（`index-package-logos.ps1`）写入时返回拒绝访问；从 PowerShell/.NET/子 `cmd.exe` 在同一目录创建、重命名文件均成功。临时尝试 `Uninstallable=no` 的诊断构建仍失败，该实验设置已撤销。安装器为何以受限方式写目标目录尚未查明，因此不能把 Inno 包标记为安装验证通过。
- 为恢复可用性，已将新 `233View.exe`、`233View.Thumb.dll`、`package-logos.sha256`、`index-package-logos.ps1`、`clear-thumb-cache.ps1` 直接复制到现有安装目录，逐文件 SHA-256 与 `dist`/工具源一致；启动已安装 `233View.exe` 4 秒，进程响应正常后结束。旧卸载记录仍保留，未完成一次新的 Inno 安装。缩略图缓存以新脚本清理并写入稳定 marker，随后真实 Shell 集成测试通过。安装器的目标目录写入失败仍需单独修复。

### 2026-12-21 可用的一键安装器

- 脚本型一键安装器位于 `installer\iexpress\`：`Install-233View-2.1.2.cmd` 调用 `install.ps1`，从同目录 `payload.zip` 解出完整程序，覆盖当前用户安装目录，调用 `register-thumb.ps1` 注册缩略图并刷新索引，再执行一次性缓存脚本并创建桌面/开始菜单快捷方式。`install.ps1` 带 UTF-8 BOM，批处理为 ASCII + CRLF。
- 从命令行实际运行 `Install-233View-2.1.2.cmd`（设置 `V233_NO_PAUSE=1` 仅供自动测试），退出码 0、stderr 为空；程序文件由安装器完整提取，安装后的主程序/DLL 哈希不变，重新生成的索引含 2565 个唯一摘要。再次用真实 Shell 请求 Notepad 图标返回 256×256，PNG 角标主色像素数 0。旧的 Inno 卸载记录仍保留；脚本安装器没有新建自己的 Add/Remove 卸载项。
- 曾尝试自行编译 C# WinForms 安装器和 IExpress SFX；在当前执行环境中这类新编译的子 EXE 写目标目录或 TEMP 均被拒绝（PowerShell/CMD 脚本可直接完成），因此两者均未交付。最终交付 `release\233View-2.1.2-20261221\233View-2.1.2-Installer.zip`，解压后运行其中的 `Installer\Install-233View-2.1.2.cmd`；便携 ZIP 仍单独保留。

## 2026-12-21：2.1.3 发布包修复与验收

- 版本升至 2.1.3，`V233_BUILD_ID=20261221`；`make-portable.ps1` 与 `make-installer.ps1` 改为按空白读取 build id 并在缺失时失败，不再静默写出 `Build=0`。
- 便携版不再用 build id 决定缓存迁移：首次登记或迁移失败重试都会调用 `-ClearThumbnailCache`，成功后在工作目录对应的状态文件写入稳定 `Migration=package-icon-badge-v1` marker，后续同目录安装只更新 `Build`。
- Inno 路线修正旧 2.1.2 无 `InstallData`、同版本修复安装和失败重试逻辑；Inno 分支保留但本次实际交付仍是已补齐生命周期的脚本安装器。
- `installer\iexpress` 增加 `uninstall.ps1` / `Uninstall-233View.cmd`。`install.ps1` 将卸载器复制进安装目录，写入 HKCU `Uninstall\{GUID}_is1` 记录（复用原 Inno AppId 替换旧项），创建开始菜单卸载快捷方式并清理旧 `unins000.*`；卸载器注销缩略图扩展/索引刷新任务，恢复受管 `ShowTypeOverlay`、删除注册表/快捷方式，并可选清理 `%LOCALAPPDATA%\233View`、`%LOCALAPPDATA%\cache\233View`、`%APPDATA%\233View`。
- 索引刷新：`register-icon-index-task.ps1` 注册当前用户的登录与每日计划任务；`thumb_provider.cpp` 按索引文件时间与大小热重载快照；233View 启动时在索引超过 24 小时时后台刷新，任务计划不可用时仍由启动兜底。
- `uninstall.bat` 补删 `%LOCALAPPDATA%\cache\233View`；`register-thumb.ps1` 只删除仍指向本程序 `icons` 目录的 `DefaultIcon`，注销时清理 `CacheMigration` 与刷新任务。
- 验证：Windows PowerShell 5.1 脚本解析 20 个文件全部通过；SHA-256 匹配单测通过；隔离 `LOCALAPPDATA` 模拟确认便携版首次传 `-ClearThumbnailCache`、成功后重复安装不重复清理；索引脚本在临时目录生成 2529 个唯一摘要；同一进程内先请求普通 PNG 再写入匹配索引，输出发生 1174 个像素变化，确认 DLL 热重载生效。
- `make-installer.ps1` 增加真正可用的 `-OutDir` 与 ISCC `/O` 参数传递；修正后编译成功：`build\inno-check-2.1.3\233View-2.1.3-setup.exe`（v2.1.3 / build 20261221，14.6 MB）。该 Inno 包仅作编译回归，本次正式交付仍是 ZIP 脚本安装器。
- 2.1.3 交付物由 `tools\make-release.ps1` 生成在 `release\233View-2.1.3-20261221`：`233View-2.1.3-Installer.zip`、`233View-2.1.3-portable.zip`、`SHA256SUMS.txt`、`BUILD-INFO.txt`。
- 旧的 `233View-2.1.2-20261221` 交付目录已移到 `build\superseded-release-233View-2.1.2-20261221`，避免误发带缺陷的 2.1.2 包。
- 完全权限下完成实机回归：对既有 2.1.2 Inno 安装运行 2.1.3 安装器，退出码 0；安装后的 `233View.exe`/`233View.Mcp.exe`/`233View.Thumb.dll` 与 payload 哈希一致，ARP 显示 `233VIEW 2.1.3` 且 `UninstallString` 指向 `Uninstall-233View.cmd`，旧 `unins000.*` 和旧 Inno 属性已清除，开始菜单同时有程序与卸载快捷方式。
- 计划任务实机验证：注册 `233View Package Logo Index` 成功，状态 Ready，触发器为登录和每日 03:30，动作指向安装目录的 `index-package-logos.ps1`；手动启动任务 `LastTaskResult=0`，索引 2565 行、2565 个唯一摘要。
- 按 ARP 的 `QuietUninstallString` 实际卸载，退出码 0；程序目录、ARP 项、CLSID/扩展注册、计划任务、开始菜单/桌面快捷方式、`Software\233View` 均清除；静默卸载保留用户数据（`%LOCALAPPDATA%\233View` 与 `%LOCALAPPDATA%\cache\233View`）。再次运行安装器恢复到 2.1.3 可用状态。
- 真实 Shell 回归（最终重装后）：Notepad `txtfile.targetsize-48.png` 的 96/256 档 PNG 角标主色像素均为 0，字节相同的目录副本也均为 0；普通 `barbara.png` 的 96/256 档分别有 738/3251 个角标主色像素，普通 PNG 角标保持。
- 交互式 MessageBox 的“删除用户数据”分支和从 Windows 设置界面鼠标点击卸载未单独点击走查；对应的 `-Silent`/ARP 实际调用路径、注册表清理和文件清理已实测，保留/删除路径差异仅在用户数据目录处理。

### 2026-12-21：正式发布物恢复为 setup.exe

- 2.1.2 交付 `Installer.zip` 只是受限环境下 Inno 安装器无法完成覆盖验证时的临时脚本兜底；它不符合历史 GitHub Release 习惯，也会让设置页“检查更新”拿不到可静默运行的 setup.exe。
- `make-release.ps1` 现重新产出 `233View-<ver>-setup.exe`、`233View-<ver>-portable.zip`、`manifest.json`、`SHA256SUMS.txt`、`BUILD-INFO.txt`，并同步到 `out\`。manifest 的 `url` 为相对安装包名、`sha256/size` 与 setup 文件一致，设置页 updater 以 `/SILENT /SUPPRESSMSGBOXES /NORESTART` 启动 setup.exe。
- 最终 Inno setup 实机验证：旧 2.1.2 覆盖升级到 2.1.3 成功；任务注册为 Ready；静默卸载清理 ARP/任务/CLSID/快捷方式并保留用户目录。期间发现旧 2.1.2 的 `unins000.dat` 会被 Inno 追加，其中旧的 `[UninstallDelete]` 用户目录项会绕过新卸载器的保留逻辑；已在 `PrepareToInstall` 删除旧卸载日志，由新 setup 重建，升级与卸载前后用三个用户目录哨兵文件复测均保留。
- 临时 `Installer.zip` 已移到 `build\superseded-script-installer-233View-2.1.3.zip`；正式 release 目录只保留 setup.exe、portable.zip、manifest.json、SHA256SUMS.txt、BUILD-INFO.txt。

### 2026-12-21：2.1.4 升级缓存补丁

- 2.1.3 升级后旧用户仍复现 TXT/Notepad `PNG` 角标。原因是 2.1.3 只清 `thumbcache_*.db`，没清 Explorer 的 `iconcache_*.db`；同时 Inno 安装阶段没有结束持有旧缩略图 DLL 的 `dllhost`，旧 DLL 或图标缓存可以继续服务到重启。
- 2.1.4 仍保留 `.png` 等格式的防呆角标和 AppX SHA-256 豁免，只修复刷新链路：
  - `installer/233view.iss` 在 `PrepareToInstall` 结束加载 `233View.Thumb.dll` 的 `dllhost`，并在检测到旧安装且没有 v2 标记时触发一次缓存迁移 v2。
  - `tools/clear-thumb-cache.ps1` 迁移标记升级为 `package-icon-badge-v2`；会结束 Explorer（处理 Windows 自动重启后的新进程）、删除 `thumbcache_*.db` 与 `iconcache_*.db`、重新启动 Explorer，并调用 `ie4uinit -show`。标记只在全部成功后写入。
  - `register-thumb.ps1 -ClearThumbnailCache` 改为复用同一脚本；便携版状态 marker 改为 `Migration=package-icon-badge-v2`，旧的 2.1.3 便携用户也会触发一次刷新。
- 实机验证：从 2.1.3 状态（移除 v2 标记）用最终 2.1.4 setup `/SILENT` 升级，日志显示 `clear-thumb-cache.ps1` exit 0；Explorer PID `62788 → 30436`，`thumbcache/iconcache` 文件全部重建；本地与 HKCU 均为 v2 marker；版本 2.1.4、ARP 2.1.4、任务 Ready。最终真实 Shell 回归：Notepad `txtfile.targetsize-48.png` 的 96/256 档角标像素为 0，普通 `barbara.png` 为 738/3251。随后再运行同版本修复安装，未出现 clear-thumb-cache 的 Run 项，Explorer PID 保持不变，v2 marker 存在。
- 调试中发现 Explorer 被结束后 Windows 会自动拉起新进程，最初脚本因等待 “无 explorer 进程” 而失败；已改为在删除被锁缓存文件时再次结束自动拉起的 Explorer 并重试，实测一次通过。

### 2026-12-21：2.1.5 格式判定改为后缀优先

- 用户反馈部分 `.png` 图片被识别成 SVG。定位到 SVG 插件探针在文件前 4KB 任意位置查找 `<svg`，PNG 的 XMP/tEXt 等元数据中出现该字符串就会误命中；`PickForPath` 还保留“SVG 探针可以覆盖任意已知后缀”的特判，看图器则直接调用 `PickFor(head)` 忽略了文件名。
- 2.1.5 调整：`PickForPath` 有后缀时完全按后缀路由，原生位图后缀直接交 WIC/Qt，插件后缀按插件声明匹配；无后缀才走内容嗅探。`PickFor` 对 PNG/JPEG/GIF/BMP/TIFF/WebP/HEIC/AVIF/JXR/DDS 等原生魔数先返回 nullptr。看图器 `LoadViaPlugin` 改用 `PickForPath`；缩略图角标优先使用文件名后缀，匿名流无文件名才用魔数。SVG 探针收紧为仅接受 XML 开头后的根元素 `<svg`（允许 BOM、XML 声明、注释、DOCTYPE）。
- 回归：构造 IHDR 后带 `<svg` tEXt 块的合法 1296×899 PNG。路由测试通过：PNG 魔数无路径流/`<svg` 元数据 PNG/`.png` 后缀均不选 SVG；`.svg`、`.psd` 后缀选中对应插件；无后缀 SVG 仍被正确嗅探。看图器加载测试返回 `ok=1 size=256x177 format=PNG`。
- 缩略图对比：旧 2.1.4 DLL 对同一文件 96 档输出 689 个 SVG 角标主色像素、0 个 PNG 角标像素；新 2.1.5 DLL 输出 738 个 PNG 角标主色像素、0 个 SVG 角标像素。
- 边界：后缀优先意味着真实内容与后缀冲突的文件（例如实际是 SVG 文本但命名为 `.png`）不再被自动纠错，按用户显式选择的格式处理；这与“角标和路由以文件名后缀为准”的策略一致。

### 2026-12-21：2.1.6 角标与打开解耦

- 2.1.5 把所有路由都改成后缀优先，导致实际是 SVG 文本但后缀为 `.png` 的文件打不开；这是把“防呆角标”与“实际解码”错误绑定。2.1.6 修正为：打开/解码内容优先（原生位图魔数先拦截，强内容探针可纠正错误后缀，扩展名只给 OBJ/STL 等弱探针格式兜底）；缩略图角标始终优先使用文件名后缀，二者互不限制。
- 同时修复 2.1.5 本机/用户升级后角标不刷新：2.1.4/2.1.5 已写过 v2 marker，2.1.5 安装不再清 `iconcache`。2.1.6 将迁移 marker 升为 `package-icon-badge-v3`，从 2.1.2–2.1.5 升级会再清一次 thumbcache+iconcache 并重启 Explorer，全新/同版本修复不重复。
- 回归：PNG 元数据含 `<svg` 的 `.png`：内容探针返回原生位图（空插件），看图器加载为 `PNG 256x177`；实际 SVG 文本命名为 `.png`：内容探针选中 `svg`，decoder_probe 解码 10x10 SVG 成功；缩略图角标仍按后缀输出 PNG（旧 2.1.4 为 689 SVG 像素/0 PNG，新 2.1.6 为 738 PNG 像素/0 SVG）。
- 边界：格式探测仅用于打开/解码；防呆角标永远代表文件名后缀，不承诺展示真实编码格式。真正后缀错误的文件可能“角标显示 PNG、打开内容却是 SVG”，这是刻意解耦。

</details>
