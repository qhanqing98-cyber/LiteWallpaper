# src/AGENTS.md

## 文件职责

| 文件 | 职责 |
|---|---|
| `main.cpp` | `App` 与消息循环：启动、命令路由、托盘、日志、`TestTick` 帧数验证 |
| `settings.cpp` | 原生设置窗口（控件、DPI、状态展示），不持有播放器、不解码 |
| `player.cpp` | Media Foundation + D3D11 视频播放与渲染线程 |
| `webhost.cpp` | WebView2 宿主，跑 scene / web 壁纸，与 `web/player.html` 通信 |
| `desktop.cpp` | 挂到 Explorer 的 `WorkerW`、主屏覆盖检测、预览窗口 |
| `workshop.cpp` + `workshop_parse.h` | 扫描工坊目录、读 `project.json`（顶层字段解析） |
| `library.cpp` | 工坊壁纸选择对话框 |
| `policy.h` | 与 Windows 无关的纯逻辑：`ShouldPlay`、`CenterCrop`、`ResetWallpaperState` |
| `statefile.h` | `video.txt` 的行格式：`ParseSavedWallpaper` / `FormatSavedWallpaper`（兼容旧格式） |
| `worker.h` | 唯一的 WorkerW 查找实现（desktop 与 webhost 共用，不再各抄一份） |
| `worker_gate.h` | 0x052C 闸门：每个 Explorer 实例最多触发一次 |
| `text.h` | 宽字符 ↔ UTF-8（唯一实现，替代原先 main.cpp 与 diag.h 两份） |
| `diag.h` | 崩溃可观测性：`CRASH`/`TERMINATE` 写进 `engine.log`（`diag::SetStage`/`diag::Mark`） |
| `common.h` | 错误类型、`WM_APP` 起的自定义消息 |

## 规矩

- 新逻辑优先写成不依赖 Windows 的纯函数放进 `policy.h`（或同风格的纯头文件），好被 `tests\` 覆盖；
  碰不到窗口和 COM 的逻辑没有理由塞进 `main.cpp`。
- 跨线程只用消息（`PostMessage`）加 `std::atomic` / 条件变量；`WM_APP+N` 消息常量统一在 `common.h` 里加，不要就地写字面量。
- `Player::RenderFrame` 的调用者必须持有 `mutex_`；改锁顺序前先确认渲染线程与 UI 线程不会反向等待。
- 失败要能被看见：错误走 `Report`（日志 + 界面或托盘提示），不要只 `OutputDebugString`。
- 线程和 COM 回调必须自己 try/catch：异常从 `std::thread` 或 WebView2 回调里逃出去就是进程静默消失
  （托盘图标残留、`engine.log` 一行都没有）。回调里只做排队，重活 `PostMessage` 回 UI 线程处理。
- 排查"程序自己没了"先看 `%LOCALAPPDATA%\LiteWallpaper\engine.log`：有 `STOP` 行是干净退出，
  有 `CRASH ... stage=...` 是访问违例，有 `TERMINATE ... stage=...` 是未捕获 C++ 异常，什么都没有才是真静默。
- 中文路径是常态：文件 API 一律宽字符，只在写日志时转 UTF-8。
