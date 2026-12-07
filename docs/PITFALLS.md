# 踩坑记录

这些是实际调试中撞出来的，改代码前先看一遍能省几个小时。

## 1. WebView2 当壁纸跑：帧率为 0

**现象**：`mount()` 成功、窗口可见，但页面里的 `frames` 一直不动，也没有报错。

**原因**：壁纸窗口永远被别的窗口盖着，Chromium 的遮挡检测（native window occlusion）会把它的 `requestAnimationFrame` 降到停摆。

**解法**：建环境时给 `CreateCoreWebView2EnvironmentWithOptions` 传 `AdditionalBrowserArguments`：

```
--disable-features=CalculateNativeWinOcclusion
--disable-backgrounding-occluded-windows
--disable-renderer-backgrounding
```

**怎么验证**：让页面每几秒把帧数 `postMessage` 回宿主写日志，别看截图。
另外**不要用 `--headless` 验**：无头模式下 rAF 本来就不跑，会误判成渲染失败。

## 2. `project.json` 里的 `"type"` 有多个

创意工坊的 `project.json` 里，`general.properties.<属性名>.type` 会出现 `"color"` / `"slider"` / `"bool"`，
而且**排在顶层的 `"type"` 之前**。直接找第一个匹配，会把所有壁纸都判成"非 video"而全部跳过。

**解法**：按 JSON 层级只读顶层对象（跟踪 `{}` 深度、跳过字符串与转义），见 `src/workshop_parse.h` 的 `JsonTopLevelString`。

## 3. `0x052C` 会泄漏 WorkerW，拖垮桌面

**现象**：桌面壁纸用久了，文件资源管理器点不开、桌面卡顿。

**原因**：`SendMessageTimeout(Progman, 0x052C, ...)` 每发一次，Explorer 就新建一个 `WorkerW`。
早期实现在每次挂载壁纸时都无条件发（`webhost.cpp` 每次 `Play`、`desktop.cpp` 每次 `AttachToDesktop`），
连续切换几十次后系统里堆了 50+ 个隐藏 `WorkerW`。

**解法**：先枚举现成的 `WorkerW`（属于 Explorer、且没有 `SHELLDLL_DefView` 子窗口）直接复用；
找不到才发一次 `0x052C`，并且每个进程最多发一次。

**回归验证**：重启 Explorer 后统计 `WorkerW` 数量 → 启动应用 → 连续切换 3 次壁纸 → 数量应保持不变。
（修复见提交 `b03bf4c`，修复前每次切换 +1。）

## 4. `place()` 二次缩放 DPI

设置窗口的 `place()` 内部已经按 DPI 缩放了坐标，若再传"像素值"（例如 `(width - gap) / 2`），
就会被二次缩放，控件被推出窗口（表现为按钮看不见）。像素坐标要么直接 `MoveWindow`，要么全流程统一用 DIP。

## 5. 构建前必须先结束进程

`LiteWallpaper.exe` 正在运行时链接会失败：`LINK : fatal error LNK1104: 无法打开文件 "…\LiteWallpaper.exe"`。
构建脚本里先 `Stop-Process -Name LiteWallpaper` 再编译。

## 6. 场景首帧慢，别当失败

大的 `scene.pkg`（40 MB+）解码要十几秒。首帧看门狗设成 30 秒，
超过才判定失败并回退到 Wallpaper Engine；不要因为十几秒没出画面就认定引擎不支持。

## 7. 裁剪缓存的"已计算"标志不能拿 `Crop{}` 当哨兵

**现象**：16:9 视频在 21:9 显示器上被横向拉伸约 33%，与"等比例铺满 · 居中裁剪"的文案不符。
在 16:9 显示器上完全看不出来，所以藏得很深。

**原因**：为省掉每帧的宽高比查询，给裁剪矩形加了缓存，并用
`if (!(crop.right > crop.left)) 才重新计算` 当"还没算过"的判断。
但 `Crop{}` 的默认值是 `{0, 0, 1, 1}`，`right > left` 恒成立，于是条件永远为假，
`CenterCrop` 从未被调用，源矩形恒为整幅画面。

**解法**：用独立的 `bool cropValid_`，不要让数据本身兼任"是否有效"的哨兵。

**怎么验证**：日志里搜 `CROP`。正确时每次换视频/换窗口尺寸只出现一行，
例如 `CROP video=1.778 screen=1.938 -> 0.000 0.041 1.000 0.959`（上下各裁 4.1%）。
如果一行都没有，就是没算；如果每帧一行，就是缓存失效了。

## 8. 换壁纸不要整块重置 `PlaybackState`

**现象**：`--start-paused` 启动后切到场景壁纸，壁纸立刻开始渲染；
锁屏期间换壁纸，壁纸在锁屏时继续渲染。

**原因**：切换壁纸时代码写 `state_ = PlaybackState{}`，把 `manualPause`、
`locked`、`displayOff`、`suspended` 一起清掉了——这四项与"哪张壁纸"无关。

**解法**：`policy.h` 的 `ResetWallpaperState` 只清 `loaded/attached/covered/failed`，
其余字段原样保留。

**怎么验证**：`tests\property_tests.cpp` 的 I6；或手动：`--start-paused` 启动，
从工坊选一张场景壁纸，界面应显示"已手动暂停"。
