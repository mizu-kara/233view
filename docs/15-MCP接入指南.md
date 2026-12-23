# 233VIEW MCP 接入指南

**v2.1.7 · 2026-12-22**　[工具定义](../src/mcp/main.cpp) · [行为与目录检查](../src/mcp/tools.cpp) · [设置与历史](20-MCP设置页与AI配置方案.md)

## 1. 连接本地客户端

1. 按 `Ctrl+,`，在「AI / MCP」检查连接和写入开关。两项默认开启。只想让客户端读取信息时可以关闭设置写入。
2. 在支持 stdio 的客户端中将 command 指向实际的 `233View.Mcp.exe`，无需额外参数。安装版在 `%LOCALAPPDATA%\Programs\233View\`，便携版使用解压后的完整目录。不要单独复制 exe。
3. 若客户端使用 `mcpServers` 配置，可合并下面的条目，替换示例用户名。重启客户端或重新连接服务。

```json
{
  "mcpServers": {
    "233view": {
      "command": "C:\\Users\\USER\\AppData\\Local\\Programs\\233View\\233View.Mcp.exe"
    }
  }
}
```

## 2. 只读自检

在 Windows PowerShell 运行以下命令，便携版请改第一行。两条请求分别列出工具、检查解码器和可读目录，均不修改偏好。

```powershell
$exe = "$env:LOCALAPPDATA\Programs\233View\233View.Mcp.exe"
'{"jsonrpc":"2.0","id":1,"method":"tools/list"}' | & $exe
'{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"v233_doctor","arguments":{}}}' | & $exe
```

本轮验证得到 10 个工具和 4 个解码器（pdf、psd、scene3d、svg），加载失败 0 个。`tools/list` 能返回清单并不保证实际调用已启用。以 `v233_doctor` 的结果为准。

## 3. 工具与参数

| 查询或渲染 | 参数 | 用途 |
|---|---|---|
| `v233_doctor` | 无 | 查看插件、目录与连接状态 |
| `v233_list` | `dir`，可选 `ext`、`recursive`、`limit` | 绝对路径。默认不递归，上限默认 500，最多 5000。过滤示例 `.psd,.ai` |
| `v233_info` | `path`，可选 `stats` | 先看元数据，再决定是否把图片交给客户端 |
| `v233_render` | `path`，可选 `page`、`detail`、`image_format` | 页码从 0 开始。长边目标 `thumb` 256、`overview` 1024（默认）、`normal` 2048。输出 `png` 或 `jpeg` |
| `v233_get_settings` | 无 | 查看可读取的偏好与权限 |
| `v233_list_editors` | `ext` | 查找该格式的可用编辑器及具体版本 |

| 设置操作 | 预览参数 | 效果 |
|---|---|---|
| `v233_set_open_with` | `ext`、`exe_path` | 从候选列表选定编辑程序，改变 `Ctrl+E` 的目标 |
| `v233_reset_open_with` | `ext` | 清除此格式的手选覆盖，恢复自动查找 |
| `v233_set_setting` | `key`、`value` | 仅接受下表中的字符串 |
| `v233_undo_last_setting` | 无 | 预览撤销最近一次记录的修改 |

| key | value |
|---|---|
| `theme` | `follow`、`dark`、`light`、`pink` |
| `language` | `follow`、`zh-Hans`、`zh-Hant`、`ja`、`en`、`it` |
| `cache_cap_mb` | `0`、`256`、`512`、`1024`、`2048` |

先读取现值，省略 `confirm` 或传 `false` 预览，例如 `{"key":"theme","value":"pink"}`。将变化展示给用户，获得同意后用相同参数加 `"confirm":true` 提交，再读回核对。确认参数由客户端提供，不能假设服务会自行弹窗征求同意。不会修改 Windows 默认程序，也没有改写图片或启动外部编辑器的工具。

## 4. 目录与排障

- 查看 `allowed_roots`。服务检查用户主目录下实际存在的 `Pictures`、`Desktop`、`Downloads`、`Documents`。四者均不存在时会回退到主目录。重定向或同步盘路径需按实际结果核对。
- `path_not_allowed` 表示路径超出范围。`mcp_disabled` 表示连接被关闭。`settings_write_disabled` 表示设置写入被关闭。缺少插件时核对被启动的程序路径与同目录依赖。
- 收到降级预览时检查返回的元数据与原因。缩略图不能用于判断原始像素精度。分块和更高精度档未提供。
- 服务使用本机标准输入输出，客户端可获得文件名、元数据和图片。外部客户端可能向网络服务提交这些内容。处理敏感文件前核对客户端的数据策略。
