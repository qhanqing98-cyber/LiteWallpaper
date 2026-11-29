# AGENTS.md

LiteWallpaper：Windows 动态壁纸。C++20 / Win32 / Media Foundation / Direct3D 11，把本地 H.264 MP4
静音循环播到桌面图标后面；Wallpaper Engine 的 scene / web 壁纸用内置 WebView2 + WebWallGL 渲染。
仅 Windows 10 1903+ x64、普通用户权限，只用系统自带组件。

## 改代码前先读

- `docs/PITFALLS.md`：6 个已踩过的坑（WebView2 遮挡导致帧率为 0、`0x052C` 泄漏 WorkerW、
  `project.json` 里多个 `"type"`、`place()` 二次缩放 DPI、构建前须结束进程、scene 首帧慢）。每条都能省几个小时。
- `docs/CODE_GUIDE.md`：函数级导读；`README.md`：用户可见行为；`.impeccable.md`：界面与产品取舍。

## 构建与验证

- 首次：`scripts\fetch-deps.ps1`（拉 WebView2 SDK 与 WebWallGL，落在 `thirdparty\webview2\`、`web\`，都不入库）
- 编译 + 单测：`scripts\build.ps1`（CMake → MSVC → ctest；任一步非 0 即失败）
- 单测：`policy_and_crop`（暂停策略与居中裁剪）、`workshop_parse`（工坊 `project.json` 解析）
- 判断"能播"不看截图：看 `TestTick` 的帧数增长、`--smoke-test` 的退出码、日志里的帧计数
- 冒烟：`build\Release\LiteWallpaper.exe --video <mp4> --preview --smoke-test`（14 秒自动结束，不写设置）。
  必须带 `--preview`：屏幕上只要有最大化窗口，遮挡暂停会让帧数停在 0，冒烟就会假失败。
- 一条命令跑完构建 + 单测 + diff + 冒烟：`scripts\check.ps1`；流程细节见 `docs/WORKFLOW.md`
- 其它参数：`--preview`（普通窗口）、`--no-settings`、`--start-paused`、`--duration <秒>`、`--show-ui`
- 程序单实例运行：动手前先关掉已经在跑的实例，否则你验证的是旧进程

## 硬约束

- 不引入第三方运行时依赖；新增库或依赖前先问
- 界面：Win32 原生控件、中文文案、暖白背景、深绿状态文字、随 DPI 缩放、键盘可操作、不加额外动画
- 路径一律 `std::wstring`，文件与日志用 UTF-8（`Utf8` / `FromUtf8`）；不假设 ASCII，中文路径是常态
- 成员变量尾部 `_`；COM 用 `ComPtr`，锁与句柄用 RAII；不逐帧把画面读回 CPU
- 暂停是"多原因"模型（手动 / 锁屏 / 息屏 / 睡眠 / 遮挡）：恢复一个原因不代表其它原因消失，判断统一走 `ShouldPlay`
- 不提交 `build/`、`thirdparty/`、`web/webwallgl.global.min.js`、`.test-media/`；也不手改这些被忽略的产物

## 别做

- 不为设置窗口另起解码器：设置界面只读状态、发命令
- 不无条件发 `0x052C`：先枚举复用现有 `WorkerW`，找不到才发一次，且每进程最多一次
- 不按第一个 `"type"` 判断壁纸类型：用 `src/workshop_parse.h` 的 `JsonTopLevelString` 只读顶层对象
- 不自动 `git commit` / `git push`；不动用户已选的壁纸、`settings.ini` 与日志文件
- 产品或视觉取舍拿不准时先问项目所有者，不要自己拍

## 验证回路（缺一项就算没做完）

测试能跑、日志能看、数字能对、改动能退：

- 能跑的测试：`scripts\build.ps1` 退出码 0 + 两个 ctest 全绿；改了新逻辑就同时补一个能自动跑的用例
- 能看的日志：行为变化要在 `%LOCALAPPDATA%\LiteWallpaper\engine.log` 里有对应行（`PLAY` / `PAUSE` /
  `METRIC frames=` / `CRASH` / `TERMINATE`），不写"应该能行"
- 能量化的数字：播放与性能改动给帧数（`--smoke-test`）或 `scripts\measure.ps1` 采样，不写"感觉更流畅"
- 能回滚的提交：一次只验证一个假设、不跨多个模块；大改动前先提醒所有者提交或开分支，
  不要造出混在一起、退不回去的改动

一条命令跑前三条：`scripts\check.ps1`。详细节奏见 `docs/WORKFLOW.md`。

## 完成标准

- `scripts\build.ps1` 退出码 0，两个 ctest 全绿，`git diff --check` 干净
- 涉及播放 / 暂停 / 挂载 / 渲染的改动，按 `docs/TESTING.md` 的格式写清"怎么验证、验证到什么程度"
- 没验证的部分明确列出来（例："未做实机 30 分钟连续播放"），不要把推断写成事实
