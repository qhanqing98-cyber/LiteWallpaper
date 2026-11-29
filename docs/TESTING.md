# 本次验证记录

## 2026-11-29 崩溃可观测性 + 异常逃逸加固

- 构建：`scripts\check.ps1` 退出码 0，0 warning；`policy_and_crop` / `workshop_parse` 全绿。
- 新增：`src/diag.h`（`CRASH` / `TERMINATE` 写进 `engine.log`）、`scripts/check.ps1`（一条命令跑完验证回路）、`docs/WORKFLOW.md`。
- 崩溃记录实测（临时自测程序，验证后已删除）：
  - 空指针写 → `engine.log`：`CRASH code=0xC0000005 address=… module=… stage=render-thread`
  - `noexcept` 函数抛异常 → `TERMINATE 未捕获的 C++ 异常 stage=startup` + `TERMINATE 异常内容: boom from noexcept function`
  - 子线程中调用 terminate handler → 两行都写入，证明 `Append` 可跨线程使用
- 冒烟：`--preview --smoke-test` 退出码 0，帧数 346，日志 `SMOKE PASS: render / pause / resume`（暂停时帧数冻结、恢复后继续增长）。
- 已知局限：MSVC 下异常从 `std::thread` 逃逸（线程自身未 catch）会 fail-fast（`0xC0000409`），`std::terminate` 处理器可能不被调用；对策是线程内部必须自己 try/catch，`Player::RenderLoop` 已做。
- scene 壁纸实机验证（所有者操作，10:55–10:57）：两张场景壁纸连续切换，均正常渲染。
  - `WebWallGL scene: …\2636878454\project.json` → `WEB {"phase":"boot"}` → `WEB {"phase":"ready","id":"2636878454"}`
    → `PLAY web=1 manual=0 locked=0 displayOff=0 covered=0` → `tick` 帧数 820 → 4121（25 秒）
  - 场景 → 场景 切换（10:56:27，`3418711234`）后同样 `boot` / `ready` / `PLAY` 正常，帧数 793 → 3268，`ptr` 递增、`err` 为空
  - 这段正是 `web_.Stop()` + `generation` 失效后再开新场景的时序，全程没有 `CRASH` / `TERMINATE`，说明晚到回调的处理在真实回调节奏下站得住
- 日志里 10:15–10:17 的 `CRASH` / `TERMINATE` 行来自崩溃自测程序（`module=…\diag_selftest.exe`），**不是本程序的崩溃**；该程序验证完已删除。
- 仍未验证：回退到 Wallpaper Engine 的分支（`OpenWithWallpaperEngine`）在 WebView2 失败时的真实触发；30 分钟连续播放与电池功耗。

## 设置窗口与全屏暂停开关

- x64 Release 编译成功，播放策略和裁剪测试通过。
- 策略测试覆盖：遮挡暂停默认开启；关闭后允许继续播放；关闭开关仍不能覆盖手动暂停、锁屏和显示器关闭。
- 实际原生窗口已检查：空状态、正在播放状态、中文文件路径、复选框和操作按钮显示正常。
- 系统视频选择器可以打开，取消后保留当前状态。
- 通过按钮手动暂停后帧数保持在 1422，恢复播放后继续增长。
- 手动暂停期间关闭全屏暂停开关，仍显示“已手动暂停”，帧数不增加。
- 重新加载当前视频后帧数重新计数并继续增长。
- 返回托盘后进程继续运行；重复启动恢复同一个设置窗口；退出按钮可以结束进程。
- `git diff --check` 通过；构建目录、生成的程序、测试素材、ZIP、Visual Studio 和 WorkBuddy 本地目录均被忽略。

## 验证范围

本次没有完成当前版本的 30 分钟持续播放或电池功耗测试，也没有实机验证所有 Windows 版本、DPI、游戏全屏模式及 Explorer 重启。现存约 91 秒的旧性能采样仅作为历史记录。新开关使用本地 `settings.ini` 保存；代码已接入启动读取，人工复测可关闭开关、退出并重新启动确认。
