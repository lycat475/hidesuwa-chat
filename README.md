# hidesuwa-chat（隐形便笺 Agent）

常驻托盘的单文件桌面 AI 便笺：全局热键呼出一条 300×30 小白条，输入即问，回答直接进剪贴板，不显示思考过程。

[下载最新版](https://github.com/lycat475/hidesuwa-chat/releases/latest) · 轻量版约 400 KB，Windows 10 x64 直接运行，无运行依赖。

## 快速开始

1. 运行 `hidesuwa-chat.exe`；首次启动（或未配置 Key）会自动显示输入框。
2. 粘贴 DeepSeek API Key（`sk-...`）回车。Key 写进 exe 尾部叠加层（XOR 混淆，不是加密）并自动重启一次；之后 exe 拷到哪都自带 Key，**请勿外传填过 Key 的 exe**。Release 附件为不含 Key 的纯净版。
3. 平时只驻留托盘，`Ctrl+Shift+Space` 呼出/收起；`--show` 可强制显示窗口。
4. 输出会自动复制到剪切板。

## 使用

| 操作 | 说明 |
|---|---|
| `Enter` / `Shift+Enter` | 发送 / 换行（输入框自动增高） |
| `Esc` | 隐藏窗口；回答中按下则中止当前请求 |
| `Ctrl+N` | 新会话 |
| 拖动窗口边缘空白处 | 移动窗口（位置自动记忆） |
| `Ctrl+V` | 粘贴图片（最多 4 张，随消息发送） |
| 点击右侧状态符号 | 展开/收起回复面板（`…` 处理中、`.` 已复制、`;` 复制失败；有待发图片时输入框显示 `图`） |
| 回复面板滚轮 / 滚动条 / 拖选到上下边缘 | 上下滚动（面板固定显示一行半） |
| 面板内 `↑` / `↓` | 翻看最近 10 条回答 |

| 指令 | 作用 |
|---|---|
| `/new` | 新会话 |
| `/stop` | 中止当前请求（被中止的一轮不写入历史） |
| `/usage`、`/usage reset` | 查看 / 清零累计用量（请求次数、输入输出 tokens、缓存命中率） |
| `/model`、`/model 模型名` | 查看 / 切换模型 |
| `/thinking`、`/thinking off\|low\|high\|max` | 查看 / 设置思考等级（默认 `high`） |
| `/key sk-...` | 更换 API Key（同时更新 exe 尾部 Key） |

## 功能

- **对话**：流式返回（处理中展开面板可见逐字输出）；Markdown 渲染（标题、粗体、斜体、列表、代码块），LaTeX 转 Unicode 近似（`E=mc²`、`√x`）；回答自动复制为纯文本（CRLF 保留段落/列表/缩进，面板手动选中复制同样保留换行）。
- **Agent 工具**：`run_command`（PowerShell，默认 60s、最长 180s）、`read_file`、`write_file`、`list_files`、`fetch_url`（≤6000 字节）、`web_search`（Bing RSS，免 Key，≤10 条）。单轮最多 8 次工具循环，只把最终答案复制给你；工具调用在后台进行，不弹控制台。
- **上下文**：每轮自动瘦身（清旧思考、只留最近一张图、截断超长旧消息）；估算历史超约 10 万 token 时后台生成滚动摘要并保留最近 3 轮；超约 16 万 token 丢弃最旧消息兜底。`/new` 同时清空历史和摘要。
- **隐蔽性**：窗口默认对屏幕录制/截图隐藏（`WDA_EXCLUDEFROMCAPTURE`，仅 Windows 10 2004+ 有效）；常驻托盘无控制台；不写环境变量、注册表或 `%APPDATA%`；显示在任务栏；无开机自启。`contentProtection: false` 或 `HIDESUWA_NO_PROTECT=1` 可关闭录屏隐藏。
- **数据位置**：Key 在 exe 尾部叠加层；配置、会话、摘要、最近回答、用量在 exe 的 NTFS 备用数据流（`config.json`、`sessions_latest.json`、`sessions_summary.txt`、`sessions_recent.json`、`sessions_stats.json`）。资源管理器里只看到一个 exe，删除即全部清除。FAT/exFAT 等不支持 ADS 的文件系统自动退回 exe 旁 `data\` 目录；若 exe 旁有旧版 `data\`，首次运行只复制导入、不改旧目录。默认模式下工具工作区在 `%TEMP%\hidesuwa-chat-rt-<hash>`，退出自动删除。

## 配置

`config.json`（exe 数据流，旧版为 `data\config.json`）：

```json
{
  "hotkey": "Control+Shift+Space",
  "hideOnBlur": false,
  "autoCopy": true,
  "showOnStart": false,
  "contentProtection": true,
  "model": "deepseek-flash",
  "thinking": "high",
  "baseUrl": "https://api.deepseek.com",
  "window": { "x": 0, "y": 0, "width": 300 }
}
```

- `hideOnBlur` 点击别处即隐藏；`autoCopy` 自动复制；`showOnStart` 启动即显示；`baseUrl` 可改为其他 OpenAI 兼容接口（需支持流式输出与 tools）；`window` 位置宽度拖拽后自动保存；热键被占用时自动回退到 `Control+Shift+Space`。
- `HIDESUWA_DATA_DIR` 可强制用文件夹存储（调试用；旧名 `MEMO_DATA_DIR` 仍兼容）。

## 构建

- **轻量版**：需要 MinGW-w64 的 `g++`/`windres`（依次查找 `MINGW_ROOT`、`C:\mingw64\bin`、PATH）。执行 `powershell -File lite\build.ps1` 生成 `dist\hidesuwa-chat.exe`（`-EmbedKey` 时生成 `dist\hidesuwa-chat-special.exe`）；`-EmbedKey` 会读取 `DEEPSEEK_API_KEY` 环境变量，没有则在终端里隐藏输入提示你填写，并把 Key 内置进产物（产物含 Key，切勿分发）。源码在 `lite\`（`memo.cpp`、`agent.hpp`、`render.hpp`、`json.hpp`），图标 `lite\icon.ico` 不随仓库发布（缺失时编译报错）。
- **Electron 原型**：`main.js`、`app\`、`preload.js` 等仅作为源码留在仓库，不随 Release 发布。

## 注意

- 拷贝 exe：Key 叠加层随任何拷贝方式一起走；配置/会话/统计在备用数据流中，经压缩包/网盘/聊天传输会丢失（不影响 Key），NTFS 盘间用资源管理器复制会保留，或保留旧 `data\` 目录供首次自动导入。
