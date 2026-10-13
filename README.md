# LiteWallpaper 轻量动态壁纸

使用 C++20、Win32、Media Foundation 和 Direct3D 11 的 Windows 动态壁纸程序。把本地 H.264 MP4 静音循环播放到主屏幕的桌面图标后面，提供中文原生设置窗口和托盘操作。

## 功能特性

- **原生设置窗口**：选择视频、暂停／继续、重新加载、查看当前文件与状态、返回托盘、退出。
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
| 依赖 | 无。仅使用系统自带组件（D3D11 / MF / DXVA） |

## 构建

需要 Visual Studio 2022（含 C++ 桌面开发组件和内置 CMake）：

```powershell
scripts\build.ps1            # 配置 + 编译 + 跑单元测试
```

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

双击 `LiteWallpaper.exe` 打开设置窗口。点击 **选择视频…**，选择本地 H.264 MP4 后自动应用到主屏幕；可以使用 **暂停播放 / 继续播放** 和 **重新加载** 控制当前视频。未选视频时，窗口会显示操作提示。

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
ctest --test-dir build -C Release              # 单元测试（播放策略 + 裁剪计算）
scripts\measure.ps1 -Video test.mp4 -Seconds 60  # 冒烟 + CPU/内存采样
```

现存的 `build/desktop-30fps.csv` 记录约 **91 秒、18 个样本**：CPU 平均约 **0.69%**（按整机逻辑处理器数归一化），私有内存峰值约 **124.08 MB**。这是添加设置窗口之前、Intel Arc Graphics 上的一段 1080p 30fps 自有测试视频记录，不能当作当前版本的 30 分钟稳定性或耗电结论。

30 分钟复测可运行 `scripts\measure.ps1 -Video test.mp4 -Seconds 1830`。保持相同视频、亮度、电源模式和其他应用；脚本前几秒测试手动暂停再恢复，随后持续播放。CSV 记录 CPU、私有内存、工作集和句柄，不记录瓦数。若桌面一直被遮挡导致自动暂停，应先关闭该开关并注意测试场景，再测真正持续播放；与 Wallpaper Engine 比较时使用同一素材和条件。

## 已知限制

- 仅支持主显示器。
- 仅支持 H.264 MP4（HEVC/AV1 未做探测分支）。
- 暂无音量选项（壁纸场景强制静音）。
- 只根据不透明前台窗口判断覆盖，不计算多个普通窗口拼接的遮挡；透明或异形窗口会保守地继续播放。
- WorkerW 属于 Explorer 的内部行为，系统更新可能改变结构；挂载失败会停止播放并提示。
- 不保证任意视频循环衔接都没有间隙，也未证明比 Wallpaper Engine 更省电。
