# 隐式不变量

这份文档列出代码里**没有写成断言、但正确性依赖它成立**的性质，并说明每一条是
「已证明」「靠约定」还是「找到了反例」。

判定分三档：

| 判定 | 含义 |
|---|---|
| **PROVEN** | 有自动测试（`ctest`）或可由代码结构直接推出 |
| **ASSUMED** | 代码依赖它，但只能靠人工检查或运行时观测，没有自动测试 |
| **VIOLATED** | 找到了具体反例；修复后应升格为 PROVEN |

反例都对应一次真实事故或一次可复现的坏输入。修掉之后，测试会替它守着。

---

## 已证明（有自动测试）

### I1 暂停是"多原因"模型

**陈述**：∀ s ∈ State, s.manualPause ∨ s.locked ∨ s.displayOff ∨ s.suspended ∨ s.failed
⇒ ¬ShouldPlay(s, pauseCovered)。
且 ¬ShouldPlay(s, true) ∧ ¬s.covered ⇒ ¬ShouldPlay(s, false)（遮挡开关只影响遮挡）。

**证据**：`src/policy.h:14-18`；`tests/property_tests.cpp` 的 I1 / I1b / I1c 三条性质，
4000 次随机状态 × 3。

**判定**：PROVEN。

### I2 裁剪矩形始终合法

**陈述**：∀ v, w ∈ ℝ, 令 c = CenterCrop(v, w)，则
0 ≤ c.left < c.right ≤ 1，0 ≤ c.top < c.bottom ≤ 1，且四个值都不是 NaN。

**证据**：`src/policy.h:30-52`；I2 性质 20000 次随机输入（含 0、-0、负数、NaN、±inf、1e308）。
另外 I2b 断言裁剪后的宽高比与屏幕一致（等比铺满不拉伸）。

**判定**：PROVEN。**这是修过的反例**，见下文 V1。

### I3 `video.txt` 格式往返

**陈述**：对任意不含 `\n`/`\r` 的 (kind, path, title)，
Parse(Format(kind, path, title)) 还原出同样的字段；旧格式（无 `kind=` 前缀）必须判为 legacy。

**证据**：`src/statefile.h`；I3 / I3b / I3c。I3c 对 6000 组随机字节断言"不崩、不产生
半截状态（判成场景壁纸却没有路径）"。

**判定**：PROVEN。**这是修过的反例**，见下文 V2。

### I4 0x052C 不泄漏 WorkerW

**陈述**：同一个 Explorer 实例（同一段连续相同的 Progman PID）内，
`ShouldTriggerWorkerCreation` 至多返回一次 true；Explorer 换 PID 后重新允许触发。

**证据**：`src/worker_gate.h`；`src/worker.h` 是唯一调用点（desktop 与 webhost 共用）。
I4 / I4b / I4c。

**判定**：PROVEN（闸门逻辑本身）。**真实 WorkerW 数量**属于 ASSUMED，见 A6。
**这是修过的反例**，见下文 V3。

### I5 `project.json` 只读顶层字段

**陈述**：无论嵌套对象 / 数组里出现多少个同名 key、顺序如何，
`JsonTopLevelString` 返回的都是顶层对象里的值；畸形输入只返回 false，不越界。

**证据**：`src/workshop_parse.h`；I5 / I5b / I5c / I5d（20000 组随机畸形输入）。

**判定**：PROVEN。**这是修过的反例**，见下文 V4。

**陈述**：`ResetWallpaperState(s)` 只清 `loaded/attached/covered/failed`，
`manualPause/locked/displayOff/suspended` 保持不变。

**证据**：`src/policy.h` 的 `constexpr ResetWallpaperState`；I6 / I6b。

**判定**：PROVEN。**这是修过的反例**，见 V5。

### I7 裁剪的"已计算"标志必须是独立 bool

**陈述**：`Crop{}` 的默认值是 `{0,0,1,1}`，`right > left` 恒成立，
所以它**不能**充当"未计算"的哨兵；必须用独立的 `bool cropValid_`。

**证据**：`src/player.h` 的 `cropValid_` + `src/player.cpp` 的 `if (!cropValid_)`；
I7 / I7b / I7c / I7d。运行日志里 `CROP` 行只出现一次（裁剪真的只算一次）。

**判定**：PROVEN。**这是修过的反例，而且是本次改动自己引入的**，见 V6。

### I8 JSON 解析失败不留半截结果

**陈述**：`JsonTopLevelString` 返回 false 时，出参 `value` 必须为空。

**证据**：`src/workshop_parse.h` 的 `out.clear()`；I8 / I8b（2000 个随机截断点）。

**判定**：PROVEN。**这是修过的反例**，见 V7。

---

## 靠约定（ASSUMED，没有自动测试）

### A1 `RenderFrame` 的调用者必须持有 `mutex_`

**陈述**：调用 RenderFrame 时 mutex_ 已被当前线程持有；`engine_`、`swapChain_`、
`backBuffer_` 的所有访问都在锁内。

**证据**：`src/player.h:28` 的注释 + `RenderLoop` 里 `lock.lock()` 之后才调用（`src/player.cpp:257`）。
`SetPlaying` / `LoadVideo` / `HasVideo` / `MediaError` 都先取锁。

**判定**：ASSUMED。没有自动测试能证明"没人从别处调用"；靠代码审查与注释。

### A2 锁顺序：渲染线程与 UI 线程不反向等待

**陈述**：不存在"渲染线程持 mutex_ 等 UI 线程、UI 线程持别的锁等 mutex_"的环。

**证据**：`RenderLoop` 在 `WaitForVBlank` 前主动 `unlock()`（`src/player.cpp:238`），
UI 线程只调用 `SetPlaying`/`Shutdown` 取 mutex_，不持其它锁进入 Player。

**判定**：ASSUMED。`Shutdown` 里 `join()` 是在**释放锁之后**做的（`src/player.cpp:283-296`），
这一点是硬要求——在锁内 join 会直接死锁。

### A3 `generation` 过滤覆盖所有异步回调

**陈述**：旧视频 / 旧 WebView2 会话的迟到回调不会污染新状态。

**证据**：
- Media Engine：`MediaNotify` 带 generation，`WM_MEDIA` 分支比较 `lp != generation_` 后丢弃
  （`src/main.cpp:685`）。`WM_FIRST_FRAME` / `WM_RENDER_ERROR` 同样比较。
- WebView2：`Impl::generation` 在每次 `Play`/`Stop` 递增，三层回调（环境 / 控制器 / 消息）
  各自先比较 `generation != impl->generation` 后返回（`src/webhost.cpp`）。

**判定**：ASSUMED。逻辑上覆盖了全部投递点，但没有自动测试（需要注入异步回调）。
`docs/TESTING.md` 里有 2026-11-29 的实机日志作为旁证（场景→场景切换无 CRASH/TERMINATE）。

### A4 `Shutdown` 幂等

**陈述**：`App::Shutdown` 与 `Player::Shutdown` 可以被调用任意多次。

**证据**：`App::Shutdown` 先做可重复的 `web_.Stop()`，再用 `shuttingDown_` 短路
（`src/main.cpp:869-870`）；`Player::Shutdown` 先置 `stopping_` 再 `join`，
`joinable()` 判断保证第二次不 join。

**判定**：ASSUMED。`~App` 与 `WM_ENDSESSION` 两条路径都会调用，靠这段逻辑。

### A5 `PrimaryCovered` 只把"真的盖住主屏"判成遮挡

**陈述**：壁纸自己、设置窗口、Progman/WorkerW/任务栏、被 cloak 的窗口、
分层/透明窗口、复杂形状窗口都不算遮挡；最大化窗口比的是工作区而不是整个屏幕。

**证据**：`src/desktop.cpp:107-136`，逐条早退。

**判定**：ASSUMED。这是"看起来在播但帧数不动"最可能的来源，
`docs/WORKFLOW.md` 把它写成已知陷阱（冒烟必须配 `--preview`）。

### A6 真实 WorkerW 数量在切换壁纸后不变

**陈述**：启动应用、连续切换 3 次壁纸（视频↔场景），系统里 WorkerW 数量保持不变。

**证据**：`docs/PITFALLS.md` #3 的回归口径（修复前每次 +1）。闸门逻辑有 I4 覆盖，
但"Explorer 实际只建了一个窗口"只能实测。

**判定**：ASSUMED。**本次没有实机验证**（见 `docs/TESTING.md` 的"未验证"一节）。

### A7 布局不会二次缩放 DPI

**陈述**：`place()` 收到的坐标已经是"逻辑像素"，内部再乘 DPI；直接 `MoveWindow` 的
调用点传的是已经算好的像素值，不能再走 `place()`。

**证据**：`src/settings.cpp:113` 的 `place` 与 `:128`/`:136-137` 的直接 `MoveWindow`，
注释写明了这条约定（PITFALLS #4）。

**判定**：ASSUMED。纯几何，但需要真实 DPI 才能测。

### A8 渲染线程内不逃逸异常

**陈述**：`RenderLoop` 的任何异常都在线程内被捕获并转成 `WM_RENDER_ERROR`。

**证据**：`src/player.cpp:224` 起整段 try/catch；WebView2 三层回调各自 try/catch。

**判定**：ASSUMED。MSVC 下异常从 `std::thread` 逃逸会 fail-fast，`std::terminate`
处理器可能不被调用（`docs/TESTING.md` 已记录）。

---

## 修掉的反例

### V1 `CenterCrop` 在 NaN 输入下泄漏 NaN（已修）

**反例**：`videoAspect = NaN`（或 `screenAspect = NaN`），其余参数正常。

**旧行为**：`if (videoAspect <= 0 || screenAspect <= 0) return c;` —— `NaN <= 0` 为 **false**，
守卫失效，进入 `videoAspect > screenAspect` 分支，`width = NaN`，`left = NaN`，
`MFVideoNormalizedRect` 带着 NaN 进 `TransferVideoFrame` → 整帧黑屏且没有错误码。
实测（对照 HEAD 的实现）：`videoAspect=NaN → top=nan`，`screenAspect=NaN → top=nan`。

**不成立的猜测**（一并记录，免得后人重犯）：`0/0` 与 `±inf` 在旧实现下**不会**泄漏——
`0/0` 被 `<= 0` 挡住，`inf` 得到的是退化但有限的矩形（`left=0.5, right=0.5`，
宽高比失效但不会黑屏）。真正的问题只有 NaN。

**修复**：改用 `!(videoAspect > 0)` 让 NaN 也落到非法分支，再加 `isfinite` 守卫，
并断言 `inset ∈ [0, 0.5)`。

**守护**：I2（20000 次随机输入，含 NaN/±inf）、I2c、I2d。

### V2 `video.txt` 的旧格式兼容只靠手验（已加固）

**反例**：升级前的用户 `video.txt` 里只有一行路径，没有 `kind=`。原 `RestoreWallpaper`
把整份字节直接当路径（包括结尾的 `\n`），路径里带换行 → `LoadVideo` 必然失败。

**修复**：`ParseSavedWallpaper` 显式区分 legacy，并剥掉尾部 `\n`/`\r`；畸形字节
经 `text::FromUtf8`（`MB_ERR_INVALID_CHARS`）退化成空串，走"没记住壁纸"分支而不是
拿坏路径去解码。

**守护**：I3 / I3b / I3c。

### V3 0x052C 的闸门修得不彻底（已修）

**反例**：`desktop.cpp` 与 `webhost.cpp` 各有一个 `static bool triggered`。
先挂视频壁纸（desktop 那份置 true）再挂场景壁纸（webhost 那份仍是 false）
→ **同一进程发两次 0x052C** → Explorer 多建一个 WorkerW。这正是 `b03bf4c` 想修的事故。

**第二处**：`triggered` 一旦为 true 就永不复位 → Explorer 重启后再也不发 0x052C，
壁纸从此挂不上，而 README 承诺"Explorer 重启后尝试重新挂载"。

**修复**：合并成 `src/worker.h` 一份实现 + `src/worker_gate.h` 按 **Explorer PID** 计数，
PID 变化时重新允许触发。

**守护**：I4 / I4b / I4c。

### V4 `project.json` 取第一个 `"type"` 会全部判错（历史事故，已有回归）

**反例**：`general.properties.schemecolor.type = "color"` 排在顶层 `"type": "video"` 之前。
找第一个匹配 → 所有壁纸都被判成非 video 而全部跳过。

**修复**：`JsonTopLevelString` 按 `{}` 深度走，只读顶层对象。

**守护**：I5（6000 组随机嵌套）、I5b（数组）、I5c（转义字符串）、I5d（20000 组畸形输入）。

### V5 换壁纸会抹掉"手动暂停/锁屏/息屏/睡眠"（已修）

**反例**（确定性，不需要竞态）：`video.txt` 记住的是一张 scene 壁纸，命令行加
`--start-paused`。`App::Run` 把 `state_.manualPause = true`，随后 `RestoreWallpaper`
走 `OpenWithWebWallpaper`，其中 `state_ = PlaybackState{}` 把 `manualPause` 清成 false，
于是"启动即暂停"对场景壁纸失效、壁纸立刻开始渲染。同一行还会清掉 `locked`/`displayOff`/
`suspended`——锁屏期间换壁纸，壁纸会在锁屏时继续渲染。

**修复**：`policy.h` 的 `constexpr ResetWallpaperState` 只清 `loaded/attached/covered/failed`；
三处 `state_ = PlaybackState{}` 全部替换掉。

**守护**：I6（4000 次随机状态）、I6b。

### V6 裁剪缓存哨兵失效，`CenterCrop` 永不执行（已修）

**反例**：21:9 显示器（2560×1080）+ 16:9 视频（1920×1080）。
`Crop{}` 的默认值是 `{left:0, top:0, right:1, bottom:1}`，`right > left` 恒成立，
而代码用 `if (!(crop_.right > crop_.left))` 判断"还没算过"——这个条件永远为 false，
`CenterCrop` **从未被调用**，`source` 恒为整幅 `{0,0,1,1}`，16:9 画面被横向拉伸 33%，
与界面文案"等比例铺满 · 居中裁剪"直接矛盾。在 16:9 显示器上看不出来，所以很难发现。

**这个 bug 是本次改动自己引入的**（为缓存宽高比而加），由不变量审计发现。

**修复**：改用独立的 `bool cropValid_`；`Crop` 不再兼任哨兵。

**实测验证**：日志里 `CROP video=1.778 screen=1.938 -> 0.000 0.041 1.000 0.959`，
只出现一次——裁剪真的算了，而且正确裁掉了上下（`top=0.041`）。

**守护**：I7 / I7b / I7c（16:9 在 21:9 上裁上下）/ I7d（21:9 在 16:9 上裁左右）。

### V7 解析失败留下半截字段值（已修）

**反例**：`project.json` 被截断成 `{"type":"video","title":"abc`。
`readString` 扫到末尾仍未遇闭合引号时 `return false`，但出参 `value` 里已经是 `"abc"`。
`workshop.cpp:130-132` 的三处 `JsonTopLevelString(json, L"title", title)` **忽略了返回值**，
于是半截标题被当成有效值显示。

**修复**：`readString` 失败路径 `out.clear()`。

**守护**：I8、I8b（2000 个随机截断点）。

### V8 `settings.ini` 被改坏会静默关掉"全屏暂停"（已修）

**反例**：`settings.ini` 里写 `PauseWhenCovered=abc`。
`GetPrivateProfileIntW` 对非数字值返回 **0**（不是传入的默认值 1），
于是 `pauseCovered_ = false`，用户的全屏/最大化自动暂停被静默关闭，
表现为"全屏玩游戏时壁纸还在后台跑"。

**修复**：改用 `GetPrivateProfileStringW` 读字符串，只认精确的 `"0"`，其余一律取默认（开启）。

---

## 已记录但未修（影响小、或需要改产品行为）

这几条来自不变量审计，我判断**不值得在本次改动里动**，理由写在每条后面。
留在文档里，避免下次有人重新发现一遍。

### C2（已修）`prof_` 的跨线程读写

性能计时被 UI 线程（`TestTick`，在 `join()` 之前）和渲染线程同时访问。
**已修**：`Profile` 的字段全部改成 `std::atomic`，`SnapshotProfile` 逐个原子读。

### C3（已修）切到 web 壁纸时 `generation_` 不自增

`OpenWithWebWallpaper` / `OpenWithWallpaperEngine` 都会 `player_.Shutdown()` 却不递增
`generation_`，旧播放器的迟到 `WM_MEDIA`/`WM_RENDER_ERROR` 会被当成当前视频出错，
把刚启动的场景壁纸打成 `failed` 并暂停。
**已修**：两处 `Shutdown()` 前 `++generation_`。
（审计标注：Media Engine 在 Shutdown 期间是否真的投递 ERROR 属于推断，未实机验证；
但代码缺陷本身是确定的。）

### C5（未修）`WebWallpaper::Impl` 的跨线程字段非原子

`generation`/`shown`/`paused`/`onError` 都是普通变量，UI 线程与 WebView2 线程并发访问。
x86-64 上对齐的标量读写实际是原子的，实践中不会崩，但严格说这是数据竞争。
**未修原因**：改成 atomic 需要连带调整 `onError`/`onMessage`（`std::function` 不能简单
atomic 化），而这条链路没有自动测试覆盖，本次不动它比乱动安全。留作后续。

### C6（部分修）错误事件可能被 `tick` 挤掉

`QueueWebEvent` 有 32 条上限，页面每 5 秒一条 `tick`，UI 线程被工坊扫描阻塞时
队列会被 `tick` 填满，看门狗的 `error` 被丢弃，界面永远停在"正在准备场景"。
**已修一半**：`!webMode_` 时收到错误会真的 `web_.Stop()`（原先只记日志，失败的
WebView2 surface 会一直挂着）。**上限本身没动**——改成"错误不参与上限"会让队列
在页面疯狂报错时无界增长，那是另一个方向的 bug，需要单独设计。

### C10（未修）日志截断可能吞掉并发的 CRASH 行

`App::Log` 在文件超过 1 MB 时以 `trunc` 打开，理论上可能截掉渲染线程刚写入的
`CRASH` 行。概率极低（需要恰好同一瞬间），且修法（改成轮转或共用互斥量）
会改变 `engine.log` 的既有语义（`docs/WORKFLOW.md` 依赖"只有一个 engine.log"）。
**未修原因**：收益小于改动风险。留作后续。

---

## 已知未覆盖

- `PrimaryCovered` 的判定（A5）没有任何自动测试，只能靠实机 + `--preview` 约定。
- 真实 WorkerW 数量（A6）需要重启 Explorer 后手工数。
- 锁顺序（A2）与 `generation` 覆盖（A3）靠代码审查，没有并发测试。
- 场景 / web 壁纸的渲染链路（WebView2）完全依赖实机，`ctest` 覆盖不到。
