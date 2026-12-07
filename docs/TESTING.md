# 本次验证记录

## 2026-12-07 性能、清理、属性测试与不变量

一次针对四件事的改动：让渲染更快、删掉真正无用的代码、把历史 bug 变成属性测试、
找出隐式不变量并修掉反例。完整的不变量清单见 [INVARIANTS](INVARIANTS.md)。

### 构建与测试

- `scripts\build.ps1` 退出码 **0**，0 warning（`/W4`）。
- `ctest` **3/3 全绿**：`policy_and_crop`、`workshop_parse`、`properties`（新增）。
- `properties` 现有 **25 条性质**，含 2000~20000 次随机输入与收缩到最小反例：
  I1/I1b/I1c（暂停多原因）、I2/I2b/I2c/I2d（裁剪矩形）、I3/I3b/I3c（video.txt 格式）、
  I4/I4b/I4c（0x052C 闸门）、I5/I5b/I5c/I5d（project.json 顶层解析）、
  I6/I6b（换壁纸保留外部暂停原因）、I7/I7b/I7c/I7d（裁剪缓存哨兵）、
  I8/I8b（解析失败不留半截值）。
- 冒烟：`--video <mp4> --preview --smoke-test` 退出码 **0**，`SMOKE PASS: render / pause / resume`。

### 性能：改了什么是可测的，改了什么是不可测的

先说结论：**「快 100 倍」在这条管线上不可能达到**，也没有达到。渲染循环被
`WaitForVBlank` 限速（实测每次约 5.8 ms 是纯等待），CPU 侧总共只占单核约 **1.7%**。
在这个基数上，任何"优化"最多只能省下几个百分点的 CPU，不可能改变体感帧率。

实测数据（1080p30 自有视频，20 秒，`scripts\bench.ps1`）：

| 指标 | 改动前 | 改动后 |
|---|---|---|
| 有效帧率 | 29.4 fps | 29.3 fps（未丢帧） |
| 每帧 CPU | 约 590–700 µs | 约 587 µs |
| 每 20 秒总 CPU | 0.34–0.41 s | 0.34 s |
| `OnVideoStreamTick` 调用 | 3226 次 / 586 帧 | 881 次 / 586 帧（跳过 72.7%） |
| tick 占 CPU | 12% | 6% |

做了什么（都有 `PROFILE` 日志行可对账，见下）：

1. **后缓冲复用**：`GetBuffer` 从每帧一次改成只在换尺寸时一次；
   `ResizeBuffers` 前显式 `ReleaseBackBuffer()`（否则 `DXGI_ERROR_INVALID_CALL`，换尺寸后黑屏）。
2. **宽高比缓存**：`GetVideoAspectRatio`/`GetNativeVideoSize` 从每帧两次改成换视频时一次，
   裁剪矩形只在视频或窗口尺寸变化时重算。
3. **自适应 tick 节流**：按实测帧间隔，距上一帧不足 80% 就不去问引擎。
   30fps 视频在 144Hz 面板上原先有 82% 的 tick 白跑（`noFrame=2257/2757`）。
   暂停恢复后清空节流状态，否则差值巨大导致节流永不生效（实测 `skipped=0`，已修）。
4. **分项计时**：`Player::Profile` + 收尾时一行 `PROFILE`，用来回答"卡在哪一步"。

**如实说明测量分辨率**：`TotalProcessorTime` 的时钟粒度是 ~15.6 ms，一次 20 秒运行总共
0.3 s 上下（约 20 个 tick），单次测量的量化误差约 **±40 µs/帧**。为此加了
`scripts\bench_ab.ps1`（交错 A/B，A,B 然后 B,A，取中位数）。用它对比"全部优化 vs 原始 HEAD"，
中位数只快 **1.04 倍**——也就是说，端到端收益在噪声量级。**不要**把上面第 1~3 条说成
"体感更快"；它们确实减少了每帧的 COM 调用与无效 tick，但没有改变帧率，也没有可测的体感差异。

`PROFILE` 实测一行（20 秒，30fps 视频）：

```
PROFILE ticks=3226 skipped=2345 noFrame=295 transfers=586 occluded=0 frames=586
        vblank_us=5817 tick_us=23.9 transfer_us=164.4 present_us=64.7
```

对账：`transfers == frames`（每次传输都成功上屏）、`ticks - skipped = 881` 次真实询问、
其中 295 次返回"没有新帧"。CPU 归因：Transfer 28%、Present 11%、tick 6%，
剩余 55% 在渲染循环之外（Media Engine 解码线程）——这一项**没有优化**，也不该在这一层优化。

### 删掉了什么（真实数字，不是百分比修辞）

`src/` 改动前 **2978 行**（`git show HEAD:` 统计），改动后 **3142 行**（+164，+5.5%）。

净增而不是净减，原因是新增了 158 行纯逻辑头文件（`text.h` / `statefile.h` /
`worker.h` / `worker_gate.h`）与性能计时；**同时删掉了 187 行**。逐文件：

| 文件 | 净变化 | 内容 |
|---|---|---|
| `webhost.cpp` | **−47** | 删掉整份重复的 WorkerW 查找 + 0x052C 触发；删掉死方法 `Active()`、只写不读的 `Impl::worker` |
| `desktop.cpp` | **−29** | 同上，删掉另一份重复实现 |
| `main.cpp` | **−15** | 删掉重复的 `Utf8`/`FromUtf8`；`RestoreWallpaper` 改调纯函数 |
| `diag.h` | **−12** | 删掉重复的 `Utf8`/`FromUtf8` |
| `library.cpp` | **−4** | 删掉从未被 `SelectObject` 的 `titleFont`、从未被读取的 `field` 画刷 |
| `settings.cpp` / `settings.h` / `webhost.h` | **−3** | 删掉只写不读的 `dark_`、`Active()` 声明 |
| `player.cpp` / `player.h` | **+93** | 后缓冲复用、宽高比缓存、自适应节流、分项计时 |
| `policy.h` | **+19** | `CenterCrop` 的 NaN/inf 守卫 |

**没有**达到"删掉一半"：真正的死代码只有约 15 行（占 `src/` 的 0.5%）。
要删一半只能砍功能（scene/web 渲染 500 行、工坊库 657 行、设置窗口 359 行），
那是产品重定义，不是清理，所以没做。

### 修掉的反例

- **V1** `CenterCrop` 在 `NaN` 输入下泄漏 NaN（实测旧实现 `videoAspect=NaN → top=nan`）。
  注：`0/0` 与 `±inf` 在旧实现下**不会**泄漏，这一点实测确认过，别当成同一个 bug。
- **V2** `video.txt` 旧格式的尾部换行没剥掉 → 拿带 `\n` 的路径去 `LoadVideo` 必然失败。
- **V3** `0x052C` 闸门修得不彻底：`desktop.cpp` 与 `webhost.cpp` 各持一个 `static bool`，
  "先挂视频、再挂场景"仍会发两次；且 Explorer 重启后闸门永久关闭、壁纸再也挂不上。
  改为按 Explorer PID 计数的共用闸门。
- **V4** `project.json` 取第一个 `"type"`（历史事故，原有手写用例，现升级为随机化性质）。
- **V5** 换壁纸时 `state_ = PlaybackState{}` 会抹掉 `manualPause`（`--start-paused` 对场景
  壁纸失效）以及 `locked`/`displayOff`/`suspended`（锁屏期间换壁纸会继续渲染）。
  改为 `ResetWallpaperState` 只清壁纸字段。
- **V6** **本次改动自己引入的 bug，由不变量审计发现**：拿 `Crop{}` 的默认值
  （`right=1 > left=0`）当"未计算"哨兵，导致 `CenterCrop` 永不执行，
  16:9 视频在 21:9 屏上被横向拉伸 33%。改用独立的 `cropValid_`。
  实测日志 `CROP video=1.778 screen=1.938 -> 0.000 0.041 1.000 0.959` 且只出现一次。
- **V7** `JsonTopLevelString` 解析失败时留下半截字段值，而 `workshop.cpp` 忽略返回值 →
  截断的 `project.json` 会显示半截标题。
- **V8** `settings.ini` 被改坏（`PauseWhenCovered=abc`）时 `GetPrivateProfileIntW`
  返回 0，静默关闭"全屏时暂停"。改为读字符串后精确匹配。

另有 **C5 / C6 / C10** 三条记录在 `docs/INVARIANTS.md` 的"已记录但未修"，
附了不修的理由（改动的风险大于收益，或需要改产品行为）。

### 未验证（不要把推断写成事实）

- **未实测 WorkerW 数量**：闸门逻辑有 I4 覆盖，但"重启 Explorer → 数 WorkerW → 切 3 次
  壁纸 → 数量不变"这条 `docs/PITFALLS.md` #3 的回归口径**本次没有执行**（需要重启用户的
  Explorer，属于会打断所有者工作的操作）。
- **未验证 scene / web 壁纸**：`webhost.cpp` 的改动（删重复 WorkerW、删 `Active()`）
  没有实机跑过场景壁纸，只保证编译与视频冒烟通过。
- **未验证** `ResizeBuffers` 路径：删 `backBuffer_` 再换尺寸的分支需要拖动/改变分辨率才会触发，
  本次没有实机验证（`--preview` 固定 960×540，全程不换尺寸）。
- **未做** 30 分钟连续播放与电池功耗测试。
- 性能 A/B 的中位数差异（1.04 倍）落在测量噪声内，**不能**据此声称变快。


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
