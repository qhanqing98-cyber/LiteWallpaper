# LiteWallpaper 轻量动态壁纸

使用 C++20、Win32、Media Foundation 和 Direct3D 11 的 Windows 动态壁纸程序。把本地 H.264 MP4 静音循环播放到主屏幕的桌面图标后面，提供中文原生设置窗口和托盘操作。

## 功能特性

- **原生设置窗口**：选择视频、暂停／继续、重新加载、查看当前文件与状态、返回托盘、退出。
- **壁纸引擎库**：列出 Wallpaper Engine 创意工坊里订阅的全部壁纸（自动从 Steam 注册表 + `libraryfolders.vdf` 定位库目录），带缩略图挑选。
  - `video` 类型：程序自己解码播放，不需要 Steam；
  - `scene` / `web` 类型：**由内置的 WebView2 + WebWallGL 实时渲染**（WebGL2，解 `scene.pkg`、跑粒子 / 骨骼 / SceneScript），不需要 Steam、也不需要 WE 在后台；
  - 内置渲染失败时自动回退到 `wallpaper64.exe -control openWallpaper -file <project.json>`（这条需要 Steam 在后台运行）。
  - 记住上次用的壁纸（视频或场景 / 网页），下次启动自动恢复；
  - 全屏、锁屏、手动暂停时停掉场景渲染，省 GPU 与电量；首帧超过 30 秒自动回退到 Wallpaper Engine。
  - 鼠标交互：壁纸在图标下面收不到事件，程序自己轮询光标并推进 `pushPointer()`，可交互壁纸（视差、鼠标跟随、点击换装）能正常响应；只有光标真的落在桌面上时才转发左键。
- **桌面图标后方显示**：挂到 Explorer 的 WorkerW 窗口下，普通应用可以正常覆盖壁纸，壁纸不抢焦点。
- **硬件解码优先**：将 D3D11 设备交给 Media Engine 请求硬件加速；是否实际使用硬解取决于视频和驱动，不能仅凭 CPU 低就判断。视频帧传到 GPU 表面，不逐帧读回 CPU。
- **自动暂停**：暂停时渲染线程休眠在条件变量上；主线程仍有每 5 秒一次的桌面健康检查。
  - 全屏或最大化的不透明前台窗口覆盖主屏幕（可关闭）
  - 锁屏、息屏、系统睡眠
  - 托盘菜单手动暂停
- **恢复与诊断**：Explorer 重启后尝试重新挂载，显示器变化后重建播放资源；加载超时提示、单实例运行、受大小限制的本地日志。程序进程崩溃不自动重启。
- **播放默认值**：等比例铺满、居中裁剪、静音循环，使用电池时继续播放。

## 系统要求

| 项 | 要求 |
|---|---|
| 操作系统 | Windows 10 1903+ / Windows 11（x64） |
| 视频格式 | H.264 MP4；音频轨可有可无，播放时强制静音 |
| 权限 | 普通用户权限即可，无需管理员 |
| 额外依赖 | 系统自带 WebView2 Runtime（Win10/11 一般已安装；scene / web 壁纸需要） |
| 依赖 | 无。仅使用系统自带组件（D3D11 / MF / DXVA） |

调代码前建议先看 [踩坑记录](docs/PITFALLS.md)：WebView2 遮挡降频、`project.json` 顶层字段、`0x052C` 泄漏 WorkerW 等。

## 构建

需要 Visual Studio 2022（含 C++ 桌面开发组件和内置 CMake）：

```powershell
scripts\fetch-deps.ps1       # 首次：拉 WebView2 SDK 与 WebWallGL（不进仓库）
scripts\build.ps1            # 配置 + 编译 + 跑单元测试
```

`fetch-deps.ps1` 会把 WebView2 SDK（NuGet）和 WebWallGL 渲染脚本分别放到 `thirdparty\webview2\` 与 `web\`，两处都已写进 `.gitignore`；换机器或升级依赖时重跑一次即可。

产物：`build\Release\LiteWallpaper.exe`

## 安装 / 卸载

### 方式一：安装包（推荐分发用）

先打出 ZIP 安装包：

```powershell
cmake --build build --config Release --target package
# 产物：build\LiteWallpaper-0.1.0-win64.zip
```

解压后在该目录执行（右键"使用 PowerShell 运行"或）：

```powershell
.\install.ps1                          # 装到 %LOCALAPPDATA%\Programs\LiteWallpaper，创建开始菜单快捷方式
.\install.ps1 -Autostart               # 同时注册开机自启（HKCU Run，当前用户）
.\install.ps1 -DesktopShortcut         # 同时创建桌面快捷方式
```

卸载：

```powershell
.\uninstall.ps1                        # 删除程序、快捷方式、自启项
.\uninstall.ps1 -RemoveSettings        # 连同 %LOCALAPPDATA%\LiteWallpaper（上次视频路径和日志）一起删
```

### 方式二：源码仓库直接装

```powershell
scripts\install.ps1 -ExePath build\Release\LiteWallpaper.exe
```

## 使用

双击 `LiteWallpaper.exe` 打开设置窗口。点击 **选择视频…**，选择本地 H.264 MP4 后自动应用到主屏幕；也可以点 **壁纸引擎库…**（托盘右键菜单里同样有「从壁纸引擎库选择…」），从 Wallpaper Engine 创意工坊订阅的壁纸里挑一个：

- **视频**：直接播放，不需要 Steam；
- **场景 / 网页**：由内置 WebView2 + WebWallGL 渲染，直接铺到桌面图标后面（不需要 Steam）。复杂工坊项目如果渲染失败，会自动回退到 Wallpaper Engine（那时才需要 Steam 在后台）。

可以使用 **暂停播放 / 继续播放** 和 **重新加载** 控制当前视频。未选视频时，窗口会显示操作提示。

**全屏／最大化时自动暂停** 默认开启。关闭后，即使主屏幕被窗口遮住，壁纸仍继续解码和播放，因此可能增加耗电。此开关不会取消手动暂停，也不会影响锁屏、息屏或睡眠时的自动暂停；勾选状态会保存，下次启动恢复。

点击 **返回托盘** 或窗口右上角的关闭按钮，只隐藏设置窗口，壁纸继续运行。单击托盘图标重新打开设置，右键打开菜单；再次启动程序也会打开已有实例的设置窗口。使用窗口或托盘菜单中的 **退出程序 / 退出** 才会停止播放并露出原静态壁纸。

窗口支持 Tab、Shift+Tab、空格以及按钮上的 Alt 快捷键，路径栏可以选中复制。错误会显示在窗口内，并写入本地日志。

上次使用的视频路径会记住（`%LOCALAPPDATA%\LiteWallpaper\video.txt`），下次启动自动恢复。

### 命令行参数

| 参数 | 说明 |
|---|---|
| `--video <MP4>` | 启动即加载指定视频 |
| `--start-paused` | 启动后暂停，不自动播放 |
| `--preview` | 不挂壁纸层，弹出普通预览窗口（调试用） |
| `--no-settings` | 不读取或保存视频路径和暂停偏好（测试用，默认开关开启） |
| `--show-ui` | 限时测试时也显示设置窗口；普通启动本来就会显示 |
| `--duration <秒>` | 运行指定秒数后自动退出（测试用） |
| `--smoke-test` | 冒烟测试：加载→播放→暂停→恢复，任一环节失败返回非 0 |

## 数据与配置

全部在 `%LOCALAPPDATA%\LiteWallpaper\`：

- `video.txt` — 上次视频路径（UTF-8，先写临时文件再原子替换）
- `settings.ini` — `[Playback]` 下的 `PauseWhenCovered=1` 表示开启全屏／最大化时暂停，`0` 表示关闭；不存在时默认开启
- `engine.log` — 运行日志（超 1 MB 自动截断），含 PLAY/PAUSE 原因、METRIC 帧计数

## 架构与数据流

```
main.cpp (App)          消息循环、操作路由、托盘、设置保存、生命周期
  ├─ settings.cpp       中文原生设置窗口、按钮、状态、DPI 布局
  ├─ workshop.cpp       定位 Steam 库 → 创意工坊 431960 → 解析 project.json（只取 video）
  ├─ library.cpp        创意工坊选择对话框（GDI+ 缩略图、键盘可操作）
  ├─ webhost.cpp        WebView2 + WebWallGL：scene / web 壁纸渲染到 WorkerW（web/ 目录是页面与引擎脚本）
  ├─ desktop.cpp        找到 Progman → 0x052C → WorkerW，创建壁纸子窗口
  ├─ player.cpp         D3D11 设备 + Media Engine 硬解 + 独立渲染线程
  └─ policy.h           纯逻辑：PlaybackState → ShouldPlay（单元测试覆盖）
```

数据流：App 收集状态（锁屏/息屏/全屏覆盖/手动暂停）→ 组成 `PlaybackState` → `ShouldPlay()` 纯函数判定 → `Player::SetPlaying()` 加锁切换 Media Engine 播放/暂停 → 渲染线程 vblank 驱动 `OnVideoStreamTick → TransferVideoFrame → Present`，首帧经 `WM_FIRST_FRAME` 通知后才显示壁纸窗口。事件用 generation 计数过滤，旧视频的迟到回调会被丢弃。

```mermaid
flowchart LR
  UI[设置按钮或托盘菜单] --> Cmd[App::Command 操作路由]
  Cmd --> File[LoadVideo 读取本地视频]
  Cmd --> Policy[UpdatePlaybackState 汇总状态与开关]
  OS[锁屏、息屏、窗口变化] --> Policy
  File --> Decode[Media Engine 解码]
  Policy --> Play[Player::SetPlaying 播放或暂停]
  Play --> Decode
  Decode --> Frame[GPU 视频帧]
  Frame --> Desktop[Direct3D → 桌面图标后方]
  Policy --> View[SettingsView::Update 刷新状态文字]
```

基础 C++ 语法、每个自定义函数的职责、线程之间的数据流，以及“为什么这样写”的学习问题，见 [代码导读](docs/CODE_GUIDE.md)。

## 测试与性能

```powershell
ctest --test-dir build -C Release              # 单元测试（播放策略 + 裁剪 + 工坊解析 + 属性测试）
scripts\measure.ps1 -Video test.mp4 -Seconds 60  # 冒烟 + CPU/内存采样
scripts\bench.ps1 -Seconds 20 -Repeat 5          # 每帧 CPU 成本（us/frame）
scripts\bench_ab.ps1 -A a.exe -B b.exe -Rounds 6 # 交错 A/B 对比两个构建
```

`ctest` 里有三个测试：`policy_and_crop`（播放策略与居中裁剪）、`workshop_parse`
（工坊 `project.json` 与 `libraryfolders.vdf` 解析）、`properties`（属性测试：
把历史上修过的每个 bug 变成随机化的性质断言，失败时会收缩到最小反例并打印出来）。

性能改动请给 `bench.ps1` 的 `us_per_frame` 数字，并注意它的测量下限：
`TotalProcessorTime` 的时钟粒度约 15.6 ms，一次 20 秒运行总共约 0.3 s CPU，
单次测量的量化误差约 **±40 µs/帧**。单跑一次说明不了问题，要用 `bench_ab.ps1`
交错跑多轮取中位数。

渲染路径的分项耗时会在限时测试结束时写一行 `PROFILE` 到 `engine.log`
（`vblank_us` / `tick_us` / `transfer_us` / `present_us`、跳过的 tick 数、上屏帧数），
用来回答"帧率上不去卡在哪一步"，而不是靠外部 CPU 采样猜。

隐式不变量清单、形式化陈述与已修反例见 [隐式不变量](docs/INVARIANTS.md)。

现存的 `build/desktop-30fps.csv` 记录约 **91 秒、18 个样本**：CPU 平均约 **0.69%**（按整机逻辑处理器数归一化），私有内存峰值约 **124.08 MB**。这是添加设置窗口之前、Intel Arc Graphics 上的一段 1080p 30fps 自有测试视频记录，不能当作当前版本的 30 分钟稳定性或耗电结论。

30 分钟复测可运行 `scripts\measure.ps1 -Video test.mp4 -Seconds 1830`。保持相同视频、亮度、电源模式和其他应用；脚本前几秒测试手动暂停再恢复，随后持续播放。CSV 记录 CPU、私有内存、工作集和句柄，不记录瓦数。若桌面一直被遮挡导致自动暂停，应先关闭该开关并注意测试场景，再测真正持续播放；与 Wallpaper Engine 比较时使用同一素材和条件。

## 已知限制

- 仅支持主显示器。
- 仅支持 H.264 MP4（HEVC/AV1 未做探测分支）。
- 暂无音量选项（壁纸场景强制静音）。
- 只根据不透明前台窗口判断覆盖，不计算多个普通窗口拼接的遮挡；透明或异形窗口会保守地继续播放。
- WorkerW 属于 Explorer 的内部行为，系统更新可能改变结构；挂载失败会停止播放并提示。
- 不保证任意视频循环衔接都没有间隙，也未证明比 Wallpaper Engine 更省电。

## 第三方组件与许可

- **WebWallGL**（MIT）——浏览器端 Wallpaper Engine 壁纸渲染核心，本项目的 scene / web 渲染由它提供；脚本随程序放在 `web/webwallgl.global.min.js`，许可见 `web/webwallgl-LICENSE.txt`。
- **Microsoft WebView2 SDK**——宿主网页渲染，按 Microsoft 的 WebView2 SDK 许可使用；运行需要系统已安装 WebView2 Runtime。
- 壁纸素材（`scene.pkg`、贴图、音视频）版权归各自作者，仅在本机播放，不随程序分发。