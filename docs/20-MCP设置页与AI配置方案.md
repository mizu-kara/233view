# 233VIEW MCP 设置页与 AI 配置

## 2.1.7 已交付的设置流程 · 2026-12-22

1. 「设置 → AI / MCP」显示连接状态和写入权限。本地命名管道传递运行状态。连接和设置写入缺省都开启，可单独关闭写入。接口以 [15 的十项工具](15-MCP接入指南.md) 为准。
2. 更换编辑器前先读当前设置并列候选，核对版本与绝对路径。看图器打开图片时使用快速查找，候选扫描由设置页或 MCP 触发。`editors.json` 缓存候选。
3. 主题、语言、缓存上限和打开方式可预览后确认。客户端应先展示差异，经用户确认再传 `confirm:true`。撤销也需确认。`mcp-history.json` 最多保留 20 条，变更后读回核对。
4. [控制层](../src/app/mcp_control.cpp) 与 [工具实现](../src/mcp/tools.cpp) 限制可写项。没有直接改 Windows 默认应用、任意执行命令或写入图片的接口。

本轮复查了工具列表和 `v233_doctor` 诊断结果。关闭权限、跨版本编辑器切换、撤销及多客户端同时修改仍需在测试配置中单独验收。

详见 [02-项目进度](02-项目进度.md)。

---

<details>
<summary>2.1 设计草案与早期实现记录（保留原编号和当时判断，展开查看）</summary>

> 2026-12-16 · 基线 v2.0.8（72414a5） · 状态：**已按需求方确认的建议实现（v2.1.0）**
>
> 目标：设置里增加「AI / MCP」分区——能看到能不能连上、AI 怎么用 233View 看图、
> AI 怎么帮用户改好设置（例如 PSD 打开方式从 Photoshop 2026 换成 2027），
> 并且把用法写清楚，避免不会用。

---

## 0. 一句话

给设置加第 8 个分区「AI / MCP」：顶部是**连接状态**，中间是**一键接入 + 防呆用法**，
下面是**允许 AI 改设置**的开关、说明和最近改动（可撤销）。
MCP 侧在只读工具之外，增加一组**只改 233View 设置**的写工具：
先列候选 → 用户确认 → 再写入。

---

## 1. 需求拆解

| # | 需求 | 对应设计 |
|---|---|---|
| 1 | 设置里加 MCP 标签 | 新分区「AI / MCP」，第 8 页（§4） |
| 2 | 支持 AI 用 233View 看图 | 已有 4 个只读工具；补上可见性、说明和验证（§3、§4） |
| 3 | AI 快速帮做设置，如 PS2027 覆盖 PS2026 | 多版本候选列表 + 写工具（§6、§7） |
| 4 | 防呆，写清楚用法 | 分步引导、复制配置、复制给 AI 的话、FAQ、报错自带下一步（§8） |
| 5 | 连接状态提示 | GUI ↔ MCP 命名管道 + 四种状态（§5） |

---

## 2. 现状（v2.0.8 实测）

- `233View.Mcp.exe` 走 stdio，一行一条 JSON-RPC，只有 4 个**只读**工具：
  `v233_list` / `v233_info` / `v233_render` / `v233_doctor`。
- 路径白名单只有 `图片`、`桌面`、`下载`、`文档` 四个目录；
  白名单在代码里写死，设置页还不能增删。
- 没有任何写设置的 MCP 工具；进程之间没有连接或状态通道。
- 设置窗口有 7 个分区（通用 / 默认程序 / 打开方式 / 百科 / 缓存 / 快捷键 / 关于），
  没有 MCP 分区。另有一个小缺陷：`settings_window.cpp` 里
  `lastPage` 与 `V233_SETTINGS_PAGE` 用 `qBound(0, …, 5)` 截断，实际只有 6 页能进。
- 打开方式：`open_with.cpp` 按「用户覆盖 `open/<ext>` → App Paths → 内置候选目录」
  探测。`Candidates()` 能列多个候选，但 `Find()` 取第一个命中；多版本共存时
  （如 Photoshop 2026 与 2027）不能保证选到新版，也没有给 AI 选择版本的入口。
- 设置保存在 `%LOCALAPPDATA%\233View\settings.ini`（QSettings IniFormat，
  写前 `.tmp` + `.bak`，未知键保留）。

---

## 3. 总体设计

1. **设置页新增分区**：导航顺序在「打开方式」后插入「AI / MCP」，
   分区索引整体后移；所有页面边界改用 `kPageCount`，顺手修掉 §2 的截断缺陷。
2. **MCP 工具扩展**：只读 4 个不变；新增读取设置、列编辑器候选、
   写打开方式、写少量设置项、撤销上一次修改。
3. **连接状态**：GUI 在 `\\.\pipe\v233.233View` 上监听；
   MCP 启动时连上并在后台每 5 秒发一次心跳；设置页显示实时状态。
4. **写入路径**：AI 改设置只走 `settings.ini` 的白名单键 + 候选 exe 校验，
   **不碰文件关联、不碰注册表、不执行 shell**；每次写前返回差异（dry-run），
   带 `confirm:true` 才落盘；写后记审计日志并留撤销记录。
   GUI 在运行时通过管道收到通知并刷新界面 / 显示提示。
5. **AI 看图**：维持现有四工具与白名单；MCP 分区的「AI 能看到什么」把工具和
   允许目录写明白，并给一段可直接复制给 AI 的说明。

---

## 4. 设置页「AI / MCP」界面

### 4.1 布局（自上而下，可滚动）

```
设置
[通用] [默认程序] [打开方式] [AI / MCP] [百科] [缓存] [快捷键] [关于]

┌─ 连接状态 ───────────────────────────────────────────────────┐
│ ● 已连接 · Claude Desktop · 已连 3 分钟 · 最近调用 12 秒前      │
│   233View 2.1.0 · MCP 2.1.0 · 5 个工具 · 改设置：允许          │
│                                     [重新检测]  [清空状态]      │
└────────────────────────────────────────────────────────────────┘

接入 AI 客户端
 [复制 Claude Desktop 配置] [复制 Cursor 配置] [复制通用 stdio 配置]

 1. 点上面的按钮，复制到客户端的 MCP 配置文件（或界面里的 MCP 设置）
 2. 完全退出客户端（托盘也要退出）再启动
 3. 对 AI 说一句：请调用 v233_doctor 确认 233View 已接通
 [复制这句话]

AI 能看到什么
 - v233_list   列出允许目录里的图片
 - v233_info   看尺寸 / 色彩 / 页数，决定要不要看画面
 - v233_render 把 PSD / AI / PDF / SVG / 3D 渲染成图给 AI 看
 - v233_doctor 检查本机解码器、允许目录、编辑器情况
 允许目录：图片、桌面、下载、文档

AI 改设置
 [✓] 允许 AI 修改 233View 设置（只改下面列出的项）
 说明：AI 必须先给你看「旧值 → 新值」，你同意后才写入；
       只允许从检测到的候选程序里选，不能乱填 exe 路径。
 最近改动：
   2026-12-16 12:00  .psd 打开方式  Photoshop 2026 → Photoshop 2027  [撤销]
   （没有改动时显示「暂无」）

常见问题（折叠）
 · 客户端里找不到工具 / 看不到 v233_*：重启客户端，确认配置里的路径存在
 · 提示 path_not_allowed：文件不在图片/桌面/下载/文档目录里
 · 改完设置后界面没变：点「重新检测」；如果 233View 正开着，它会自动刷新
 · 提示 settings_write_disabled：上面的「允许 AI 修改设置」没有打开
 · 副屏 / 任务栏图标出现角标：见设置里的资源管理器集成说明
```

### 4.2 状态卡

- 大号状态点 + 文字，状态含义见 §5.3；颜色沿用现有主题令牌，不新增特效。
- 副标题显示：客户端名、连接时长、最近调用时间、MCP 版本、工具数量、
  当前「改设置」是否允许。
- 刷新按钮立即重算；后台每秒轮询一次，只在页面可见时运行。

### 4.3 接入按钮与内容

- 「复制 Claude Desktop 配置」「复制 Cursor 配置」生成的 JSON 里
  `command` 用 `QCoreApplication::applicationDirPath()` 拼出本机真实路径；
  复制后弹 toast「已复制，粘贴后记得完全退出客户端再开」。
- 「复制通用 stdio 配置」给任何支持 stdio 的客户端（DSH 等）用。
- **不建议首版直接改客户端配置文件**：客户端可能正开着、JSON 里还有其他 server，
  覆盖会丢配置。首版只做「复制 + 检测是否已配置」，写入客户端配置留到后续评估。
- 「复制这句话」内容：
  「请先调用 v233_doctor 确认 233VIEW 已接通；看图用 v233_info / v233_render。
  如果要改 233View 的设置，先用 v233_list_editors 列出候选并让我确认，
  再调用 v233_set_open_with（confirm=true）。不要自己猜路径。」

### 4.4 设置页适配

- 五个语言（简中 / 繁中 / 日 / 英 / 意）全部补文案，遵循 docs/09 的 id 规则。
- 「恢复本页默认」只重置本页开关（允许改设置等），不动白名单、客户端配置、
  也不清最近改动历史。
- `lastPage` 保存时用新的页数；`V233_SETTINGS_PAGE` 环境变量取页也跟随。
- 原有 7 页索引都改成使用枚举常量，避免再次出现「加一页后某个 switch 错位」。

---

## 5. 连接状态设计

### 5.1 通道

沿用 docs/11 §2.4 定的命名管道：`\\.\pipe\v233.233View`。

| 端 | 行为 |
|---|---|
| GUI | 启动后创建管道并在后台线程监听；窗口退出时关闭；每秒可重试创建 |
| MCP | 启动后尝试连接（非阻塞，超时 100 ms）；连上后后台线程发心跳、收通知 |
| 连接失败 | MCP 照常工作（只读与设置写入都不依赖 GUI）；GUI 状态显示「未连接」 |

### 5.2 消息（换行分隔 JSON，UTF-8，单条上限 16 KB）

```json
// MCP → GUI
{"type":"hello","pid":1234,"version":"2.1.0","tools":9,"client":"Claude Desktop"}
{"type":"heartbeat","ts":1765940000}
{"type":"settings_changed","keys":["open/psd"],"revision":7}

// GUI → MCP
{"type":"welcome","allow_settings":true,"revision":7}
{"type":"pong","ts":1765940000}
```

- 客户端名：MCP 通过父进程名推断（claude.exe → Claude Desktop，
  Cursor.exe → Cursor，其余显示进程名或「未知客户端」）。
- GUI 收不到心跳超过 15 秒（或连接关闭）就判为断开。
- 管道只服务当前用户；不做网络、不做命令转发；GUI 对 `type` 做白名单校验。

### 5.3 四种状态

| 状态 | 判定 | 显示 | 引导 |
|---|---|---|---|
| 已连接 | 有活跃 hello + 心跳 | 绿点「已连接 · Claude Desktop」 | 可直接用 |
| 已配置未连接 | 在客户端配置里找到本机 MCP exe，但无活跃连接 | 灰点「已配置 · 客户端未运行」 | 打开 AI 客户端再试 |
| 未配置 | 未找到任何客户端配置 | 灰点「未检测到客户端配置」 | 引导点复制配置 |
| 已禁用 | 设置里关闭 MCP 连接 | 灰点「已关闭」 | 打开开关 |

检测的客户端配置路径（只读，不修改）：

- Claude Desktop：`%APPDATA%\Claude\claude_desktop_config.json`
- Cursor：`%USERPROFILE%\.cursor\mcp.json`
- 其它客户端：不自动检测，归到「未配置 / 通用」。

> 说明：MCP 进程由 AI 客户端拉起，`233View.exe` 没开时谈不上「连接状态」，
> 此时状态页打不开；打开 233View 后状态按上表显示。AI 改设置不要求 GUI 在运行，
> 下次打开 233View 时从 `settings.ini` 读取并显示最近改动。

---

## 6. MCP 工具扩展

### 6.1 工具清单

| 工具 | 类型 | 入参 | 返回 | 用途 |
|---|---|---|---|---|
| `v233_list` | 只读 | 现有 | 现有 | 不变 |
| `v233_info` | 只读 | 现有 | 现有 | 不变 |
| `v233_render` | 只读 | 现有 | 现有 | 不变 |
| `v233_doctor` | 只读 | 现有 | **扩展**：增加设置写入开关、编辑器数量、GUI 连接状态 | 排障 + AI 自检 |
| `v233_get_settings` | 只读 | `{}` | 主题/语言/缓存上限、各格式当前打开方式、候选摘要、允许改设置 | AI 改设置前先看现状 |
| `v233_list_editors` | 只读 | `{ext}` | 候选数组：`exe_path`、`display_name`、`version`、`source`、`exists`、`recommended` | 列出所有已装版本（2026、2027…） |
| `v233_set_open_with` | 写 | `{ext, exe_path, confirm?}`（`ext` 支持 `".psd,.psb"`） | 差异 `before`/`after`、`dry_run`、结果 | 设定「用哪个程序打开」 |
| `v233_reset_open_with` | 写 | `{ext, confirm?}` | 清除用户覆盖，回到自动探测 | 撤销单个覆盖 |
| `v233_set_setting` | 写 | `{key, value, confirm?}`，key 白名单：`theme` / `language` / `cache_cap_mb` | 差异与结果 | 改少量全局设置（待确认是否放开） |
| `v233_undo_last_setting` | 写 | `{confirm?}` | 恢复上一次 AI 改动 | 撤销 |

### 6.2 写入的固定协议（两段式）

```json
// 第一次：不带 confirm（或 confirm:false）——只算差异，不改文件
v233_set_open_with {"ext":".psd","exe_path":"C:\\Program Files\\Adobe\\Adobe Photoshop 2027\\Photoshop.exe"}
→ {"ok":true,"dry_run":true,"needs_confirm":true,
   "before":{"source":"auto","display_name":"Photoshop 2026","exe_path":"...2026\\Photoshop.exe"},
   "after":{"source":"user","display_name":"Photoshop 2027","exe_path":"...2027\\Photoshop.exe"},
   "message":"确认后会把 .psd 的打开方式改成 Photoshop 2027（写入 settings.ini 的 open/psd）。"}

// 用户在对话里同意后：
v233_set_open_with {... 同上 ..., "confirm":true}
→ {"ok":true,"dry_run":false,"applied":true,"revision":7}
```

- 未带 `confirm:true` 一律不落盘；AI 必须先把差异说给用户听。
- `exe_path` 必须存在于 `Candidates(ext)` 里（大小写与斜杠归一化后比较），
  否则返回 `not_a_candidate`，并在错误里附全部候选，让 AI 能自己纠正。
- 不允许 AI 传任意 exe；用户要自定义程序 -> 设置页「打开方式」里手动选。
- `ext` 不在 `SupportedExtensions()` -> `ext_unsupported`。
- 写前校验：`exe_path` 是存在的绝对路径文件；写入走 `open_with::SetUserOverride`，
  不碰注册表、不改系统文件关联。
- 返回 `revision`（设置修订号）和 `before/after`，后续可核对。

### 6.3 新增错误码（给 AI 的自纠说明）

| code | 含义 | AI 该做什么 |
|---|---|---|
| `settings_write_disabled` | 设置页「允许 AI 修改设置」关闭 | 告诉用户去设置里打开，不要重试 |
| `confirm_required` | 已经有 dry-run 结果但未带 `confirm:true` | 先征求用户同意 |
| `not_a_candidate` | 传入的 exe 不在候选里 | 看返回的 `candidates`，重新选 |
| `ext_unsupported` | 该扩展名不支持「用编辑器打开」 | 看 `v233_doctor` |
| `setting_not_writable` | key 不在白名单 | 停手，告诉用户只能改哪几项 |
| `invalid_value` | 值不合法（如未知主题） | 看返回 `allowed` |
| `undo_empty` | 没有可撤销的改动 | 结束 |

### 6.4 `initialize.instructions` 更新

把「改设置也要按流程」写进 instructions，例如：

```
看图：先 v233_info，再 v233_render（detail 从 overview 开始）。
改 233View 设置：先 v233_get_settings 看现状；改打开方式前用 v233_list_editors
列出所有已装版本并把选项说给用户；用户确认后带 confirm:true 再调用；
调用完再 v233_get_settings 复核。绝不自己猜 exe 路径，绝不改用户文件。
```

---

## 7. 多版本编辑器（PS 2027 覆盖 PS 2026）

### 7.1 现状问题

- `Candidates(ext)` 已经有扫描多个安装目录的能力，但：
  1. `Find()` 取第一个命中，不保证是最新版本；
  2. App Paths 往往指向旧版本（如 2026），会先于目录扫描命中；
  3. 没有给 MCP 暴露完整候选与版本信息；
  4. 设置页「打开方式」只能看当前程序，不方便直接在候选里切换。

### 7.2 改法

- 新增 `EditorCandidate` 结构：`exePath`、`displayName`（含年份）、`version`、
  `source`（`override` / `app_paths` / `scan`）、`exists`、`recommended`。
- 扫描时枚举 `Adobe Photoshop 20xx`、`Adobe Illustrator 20xx` 等所有年份目录，
  按年份降序排列；同一路径去重；`display_name` 直接显示「Photoshop 2027」。
- `Find()` 的自动选择顺序调整为：用户覆盖 → 最新年份候选 → App Paths
  （若无年份可判，沿用原顺序）。这样默认不会再输给旧版；
  用户显式覆盖永远优先。
- `v233_list_editors` 输出示例：

```json
{"ok":true,"ext":".psd","current":{"source":"auto","display_name":"Photoshop 2027"},
 "candidates":[
   {"exe_path":"C:\\Program Files\\Adobe\\Adobe Photoshop 2027\\Photoshop.exe",
    "display_name":"Photoshop 2027","version":"2027","source":"scan","exists":true,"recommended":true},
   {"exe_path":"C:\\Program Files\\Adobe\\Adobe Photoshop 2026\\Photoshop.exe",
    "display_name":"Photoshop 2026","version":"2026","source":"app_paths","exists":true,"recommended":false}
 ]}
```

- AI 典型对话：
  > 用户：「把 PSD 的打开方式换成 PS2027」
  > AI：调 `v233_list_editors {ext:".psd"}` → 列出 2027、2026；
  > AI：调 `v233_set_open_with`（dry-run）→ 把差异给用户看；
  > 用户同意 → AI 调 `confirm:true` → 调 `v233_get_settings` 复核。
- 设置页「打开方式」也展示候选列表（可点选切换），和 MCP 共用同一份候选数据。

---

## 8. 防呆设计

1. **页面自带分步**：复制配置 → 重启客户端 → 让 AI 调 `v233_doctor`。
2. **可复制的一句话**：不用用户自己想怎么问，直接复制粘给 AI。
3. **复制配置里的路径是真实绝对路径**：不写 `<用户名>` 占位符，避免手填出错。
4. **状态卡直接说人话**：不是「server running」而是「已连接 · Claude Desktop」。
5. **AI 侧描述写「何时用我」**：沿用 docs/11 §2.3，工具描述带工作流和禁止项。
6. **报错自带下一步**：每个错误码的中文 message 写清楚「去哪里改什么」。
7. **改设置永远先出差异**：AI 想直接改也改不了，必须先 dry-run。
8. **最近改动 + 撤销按钮**：改了哪项、旧值新值、一键撤销。
9. **FAQ 折叠区**：常见 4–5 个问题直接给答案。
10. **白名单与权限可见**：页面上明确写出只允许访问哪些目录、能改哪些设置项。

---

## 9. 安全、审计、回滚

| 项 | 设计 |
|---|---|
| 写入面 | 只允许 `settings.ini` 的 `open/<ext>` 与白名单键（`theme`/`language`/`cache_cap_mb`，待确认） |
| 不碰 | 文件关联、注册表（除已有安装器逻辑外）、用户文件、shell、系统目录 |
| 确认 | 写工具默认 dry-run，必须 `confirm:true` |
| 校验 | ext 必须支持；exe 必须是候选里且存在 |
| 开关 | 设置页「允许 AI 修改设置」；关闭后写工具返回 `settings_write_disabled` |
| 审计 | `%LOCALAPPDATA%\233View\logs\mcp-YYYYMMDD.log`：时间、工具、参数摘要、结果、old→new |
| 历史/撤销 | `%LOCALAPPDATA%\233View\mcp-history.json` 保留最近 20 次写入；`v233_undo_last_setting` / 界面「撤销」 |
| 并发 | `Config`/`open_with` 沿用原子写（`.tmp` 改名 + `.bak`），加 `revision`；GUI 收到 `settings_changed` 后重新读取，避免退出时用旧内存覆盖 |
| 兼容 | 未知键保留；旧版客户端即使不认新工具也不受影响（只读工具行为不变） |

---

## 10. 实施拆分与验收

### 阶段 A：设置页 + 连接状态（先能看见）

1. 修设置页索引截断；新增 `kPageMcp`（排在「打开方式」后）。
2. 新页面：状态卡、复制配置、AI 工具说明、FAQ、开关（先只显示不接写入）。
3. GUI 管道服务 + MCP 启动连接/心跳；四种状态判定；客户端配置只读检测。
4. `v233_doctor` 增加 GUI 连接状态。

验收：

- 开/关 233View 状态正确；启动 Claude/Cursor 触发 MCP 后 2 秒内变「已连接」；
  退出客户端 15 秒内变「已配置未连接」。
- 复制出的 JSON 能被 `ConvertFrom-Json` 解析，command 指向存在的 exe。
- 设置窗口切页、语言切换、恢复默认不串页。

### 阶段 B：AI 改设置

1. `open_with` 候选模型与排序；`v233_get_settings`、`v233_list_editors`。
2. 写工具（dry-run / confirm）、校验、错误码、白名单开关、审计、撤销。
3. GUI 收到 `settings_changed` 后刷新「打开方式」与「AI / MCP」页，并 toast 提示。
4. 设置页「最新改动 + 撤销」。

验收：

- 机器上同时有 PS2026 与 PS2027 时，`v233_list_editors` 两个都列出；
  设置 PS2027 后 `settings.ini` 的 `open/psd` 正确，界面当前程序变 2027。
- dry-run 前后 `settings.ini` 哈希不变；`confirm:true` 后才变化。
- 传任意/不存在的 exe 被 `not_a_candidate` 拒绝；关闭开关后写工具被拒。
- 点撤销恢复原值；重启 233View 后设置仍生效。
- 现有只读工具与路径白名单回归不通过项为 0。

### 阶段 C：文档与文案

- 更新 `docs/11-AI扩展设计.md`、`docs/15-MCP接入指南.md`、
  `docs/07-设置规划.md`、`docs/08-设置页面内容.md`、`CHANGELOG`。
- 五语文案补齐；README / 发布说明加「AI 接入」一句。

---

## 11. 待你拍板的决策点

| # | 问题 | 建议 |
|---|---|---|
| Q1 | 「允许 AI 修改设置」默认开还是关 | **默认开**（否则新功能像没做），但每次写入必须 dry-run + confirm，且页面有开关可关 |
| Q2 | AI 能改哪些设置 | 首版：**打开方式 + 主题 + 语言 + 缓存上限**；其它项目暂不开放 |
| Q3 | 多版本共存时自动选哪个 | 默认**选最新年份**（用户覆盖永远优先）；若希望保持旧行为（App Paths 优先），改这里 |
| Q4 | 是否本期加 `v233_open_in_viewer`（AI 让 233View 打开当前文件） | 可延后；本期先把连接与设置做好 |
| Q5 | 分区名与位置 | 叫「AI / MCP」，放在「打开方式」之后 |
| Q6 | 是否自动改客户端配置文件 | **首版只复制，不自动改**（避免覆盖已有 server 配置） |
| Q7 | 撤销历史保留多少条 | 最近 **20** 次，存 `%LOCALAPPDATA%\233View\mcp-history.json` |

---

## 12. 明确不做（本期）

- 不做 HTTP / 网络 MCP；不监听端口；不引入 ws2_32。
- 不让 AI 改文件关联、注册表、系统设置。
- 不让 AI 写用户文件、删文件、执行命令。
- 不改客户端配置文件（只复制与检测）。
- 不在 MCP 页做额外动效；沿用现有主题与组件。
- 不把白名单目录增删做成 MCP 写工具（只可在设置页手动增删，后续再评估）。

---

## 13. 实现记录（2026-12-16 · v2.1.0）

决策按 §11 建议全部采纳：写设置默认开（两段式确认）、可写 theme/language/cache_cap_mb、
自动选最新年份、分区放「打开方式」后、客户端配置只复制不自动写、历史保留 20 条。

- `src/app/mcp_control.*`：开关、白名单、历史、撤销、客户端配置检测。
- `src/app/agent_pipe.*`：Win32 命名管道客户端/服务端（无网络依赖）。
- `src/app/open_with.cpp`：`CandidatesDetailed`，扫描 Adobe 各年份目录并按年份降序。
- `src/mcp/*`：10 个工具（原 4 只读 + 6 设置），两段式 confirm、错误码、审计。
- `src/app/settings_window.cpp`：第 8 分区「AI / MCP」，状态轮询、复制配置、
  开关、最近改动与撤销；打开方式页增加候选菜单。
- `src/app/settings_data.cpp`：保存时保留未知键。
- `docs/09-多语言与文案对照.md`：新增 §4.14，已重新生成 `i18n_table.inc`。

实测（本机同时装有 Photoshop 2026 / 2027）：

- `v233_list_editors .psd` 列出 2027（scan）与 2026（app_paths），2027 为当前默认。
- dry-run 不改 `settings.ini`；confirm 后写 `open/psd`；undo 清除并回到自动选择。
- 任意不存在的 exe → `not_a_candidate`；非白名单 key → `setting_not_writable`；
  关闭写开关 → `settings_write_disabled`；关闭 MCP → `mcp_disabled`。
- 命名管道握手、心跳、工具调用状态、断开状态已在设置页验证；
  通过 MCP 改语言后 GUI 实时切换，撤销后恢复。
- GUI 保存设置不影响 AI 写入的 `open/psd`（保留未知键）。

### 13.1 2.1.1 补丁：打开图片不再扫描

2.1.0 把 KnownLocations 改成了递归遍历 Adobe 安装目录，而 main 窗口在每次加载图片后
会调 `openwith::Find()` 更新「用…打开」按钮，导致打开图片被卡 1.6–3.5 秒。
2.1.1 修复：

- `openwith::FindFast()`：只读用户覆盖、设置页扫描留下的 `editors.json` 缓存与
  App Paths；`updateOpenWithAction()` 只用它。
- 设置页 / MCP `v233_list_editors` 扫描时把候选写入
  `<配置目录>/editors.json`；用户在设置里扫描一次后，打开图片直接使用。
- `KnownLocations` 改为按已知相对路径检查，不再递归整棵安装目录。

</details>
