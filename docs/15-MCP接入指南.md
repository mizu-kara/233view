# 233VIEW MCP 接入指南（V1.1）

> `233View.Mcp.exe` 让 AI 客户端能读 PSD / PSB / AI / PDF / EPS / SVG——
> 把 agent 读不了的格式渲染成它能看的图，并附带元数据摘要。
>
> 设计见 [11-AI扩展设计](11-AI扩展设计.md)。本文只讲**怎么接**。

---

## 1. 它在哪、能做什么

`233View.Mcp.exe` 与 `233View.exe` 同目录（安装版在
`%LOCALAPPDATA%\Programs\233View\`）。四个工具，全部**只读**：

| 工具 | 干什么 | 什么时候用 |
|---|---|---|
| `v233_list` | 列目录里的图片 | 让 agent 自己发现文件 |
| `v233_info` | 元数据 + 可选统计（`flat_ratio` / 主色） | 先判断"要不要看图、看多细" |
| `v233_render` | 渲染成 PNG/JPEG（base64） | agent 需要真的看到画面 |
| `v233_doctor` | 本机能力（解码器 / 白名单 / 工具） | 排查"为什么这个格式不通" |

**访问范围**：仅 `图片`、`桌面`、`下载`、`文档` 四个用户目录，越界直接拒绝
（返回 `path_not_allowed`）。这是硬约束，不是提示。

---

## 2. Claude Desktop

编辑 `%APPDATA%\Claude\claude_desktop_config.json`（没有就新建）：

```json
{
  "mcpServers": {
    "233view": {
      "command": "C:\\Users\\<你的用户名>\\AppData\\Local\\Programs\\233View\\233View.Mcp.exe"
    }
  }
}
```

保存后**完全退出 Claude Desktop 再启动**（托盘也要退），它会在启动时拉起这个进程。

---

## 3. Cursor

`Settings → MCP → Add new MCP server`：

- **Name**：`233view`
- **Type**：`command`
- **Command**：
  `C:\Users\<你的用户名>\AppData\Local\Programs\233View\233View.Mcp.exe`

或者直接改 `~/.cursor/mcp.json`：

```json
{
  "mcpServers": {
    "233view": {
      "command": "C:\\Users\\<你的用户名>\\AppData\\Local\\Programs\\233View\\233View.Mcp.exe"
    }
  }
}
```

---

## 4. 其它 stdio MCP 客户端

任何支持 stdio 传输的客户端都一样：**command 指向 `233View.Mcp.exe`，不加参数**。
它从 stdin 读 JSON-RPC、往 stdout 写，不监听端口、不需要 token。

**端口 / HTTP 一律没有**——这是有意的：不引入"本机文件变成网络文件"的风险面。

---

## 5. 验证接通了没有

让 agent 调一次 `v233_doctor`，期望看到：

```json
{
  "ok": true,
  "decoders": [
    {"id": "psd", "name": "Photoshop 文档", "extensions": "psd;psb"},
    {"id": "pdf", "name": "PDF 文档", "extensions": "pdf;ai;eps"},
    {"id": "svg", "name": "SVG 图形", "extensions": "svg"}
  ],
  "allowed_roots": ["C:/Users/你/Pictures", "C:/Users/你/Desktop", ...],
  "tools": ["v233_list", "v233_info", "v233_render", "v233_doctor"]
}
```

`decoder_failures` 非空说明某个插件加载失败（通常是 `decoders\*.dll` 缺失或版本不匹配）。

### 命令行手动测（不依赖任何客户端）

```powershell
$exe = "$env:LOCALAPPDATA\Programs\233View\233View.Mcp.exe"
'{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"v233_doctor","arguments":{}}}' | & $exe
```

---

## 6. 推荐用法（给 agent 的工作流）

```
1. v233_list  找到文件
2. v233_info  看尺寸/色彩模式/层数，决定要不要看画面
3. v233_render detail=overview  先看整体
4. 需要读小字时才 detail=normal
```

**三条提醒**：

1. `degraded=true` 表示拿到的是降级画面（PSD 无合并图像 / 超出尺寸上限）——
   不要用它判断颜色和细节，返回里带 `degraded_reason`
2. 普通 PNG / JPG **不需要**走这个服务，agent 自己能读
3. `detail` 语义：`thumb` 256 / `overview` 1024（默认）/ `normal` 2048。
   别一上来就 `normal`——客户端可能二次降采样，白费 token

---

## 7. 排障

| 现象 | 原因 | 处理 |
|---|---|---|
| 客户端里看不到 4 个工具 | 客户端没重启 / 路径写错 | 完全退出客户端重开；确认 exe 路径存在 |
| `path_not_allowed` | 文件不在四个白名单目录 | 挪进 Pictures/Desktop/Downloads/Documents |
| `decoder_missing`（doctor 里 decoder_failures） | `decoders\*.dll` 缺失 | 重装或从安装目录补齐 |
| `decode_failed` | 文件损坏 / 无合并图像 | 看返回的 `error` 字段；`degraded` 会说明 |
| 中文变问号 | 客户端未按 UTF-8 读 | 本服务输出强制 UTF-8；换客户端或检查终端编码 |

---

## 8. 隐私与网络

- **只读**：不写用户文件（缓存目录都未启用）
- **不联网**：进程不含 `ws2_32` / `winhttp` 导入，无任何网络调用
- **无遥测**：不记录你打开了什么文件（日志只写"发生了调用"级别的信息，且默认在
  `%LOCALAPPDATA%\233View\logs\`，可随时删）

---

## 9. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-12-12 | V1.1 建立：四个只读工具、白名单、Claude Desktop / Cursor 配置 |
