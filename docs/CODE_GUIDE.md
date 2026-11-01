# 从界面到桌面：代码导读

建议先看 `policy.h` 的纯逻辑，再看 `main.cpp` 如何处理按钮，最后看 `player.cpp` 的 GPU 资源和线程。界面代码集中在 `settings.cpp`，不会为设置窗口再启动一个视频解码器。

## 先认识基础语法

```cpp
bool pauseCovered_{true};
const bool wanted = ShouldPlay(state_, pauseCovered_);
```

`bool` 是只能表示真或假的类型；`{true}` 是初始化值。变量名末尾的 `_` 是本项目标记类成员的习惯。`const` 表示初始化后不再给这个变量赋新值。函数调用括号内是参数，这里将状态和开关传给 `ShouldPlay`，取回是否应该播放的结果。

```cpp
void App::LoadVideo(const std::wstring& path)
```

`void` 表示没有返回值；`App::` 表示这是 `App` 类的成员函数；`std::wstring` 是 Windows 常用的宽字符字符串；`const ... &` 表示借用输入字符串，并且不修改它。`class` 将数据和操作这些数据的函数组织在一起，`private` 成员只能由类内部使用。

```cpp
if (id == ID_PAUSE) { /* 处理暂停按钮 */ }
```

`==` 比较两个值是否相等，`=` 才是赋值。`if` 按条件选择执行路径；`!` 表示逻辑取反，`&&` 表示条件必须同时成立，`||` 表示满足其中一个即可。

`HWND` 是 Windows 窗口句柄，可以把它理解为操作窗口所需的标识；它不是视频文件，也不是屏幕画面的内存。`obj.Method()` 操作普通对象，`pointer->Method()` 通过指针访问对象。

`ComPtr<T>` 管理系统 COM 对象引用，离开作用域时自动释放。`std::lock_guard` 和 `std::unique_lock` 在作用域内管理互斥锁；这类“创建时取得资源、离开作用域时释放”的写法称为 RAII。异常通过 `throw` 报告操作失败，用 `catch` 统一处理。

## 按钮和状态怎样流动

```mermaid
sequenceDiagram
  participant U as 用户
  participant V as SettingsView
  participant A as App
  participant P as Player
  participant R as 渲染线程
  U->>V: 点击全屏暂停复选框
  V->>A: WM_COMMAND + 操作 ID
  A->>A: Command 读取复选框
  A->>A: UpdatePlaybackState / ShouldPlay
  A->>P: SetPlaying(是否播放)
  P->>R: 唤醒，或让线程进入等待
  A->>V: Update 显示最新状态
  A->>A: SavePreferences 保存下次启动的偏好
```

开关只决定 `covered` 这个暂停原因是否参与判断。手动暂停、锁屏、息屏、睡眠和故障仍独立参与判断。恢复某个原因，不代表其他原因也已消失。

## 每个自定义函数做什么

### 程序与操作：main.cpp

| 函数 | 输入、输出和职责 |
|---|---|
| `wWinMain` | Windows 入口，建立单实例互斥量、初始化 COM、运行 `App`；重复启动时打开已有设置窗口 |
| `ParseOptions` | 读取命令行，返回 `Options`；拒绝未知或无效参数 |
| `Utf8` / `FromUtf8` | 在宽字符串和 UTF-8 之间转换，用于中文路径与日志 |
| `WindowEvent` | 接收系统窗口事件，合并成一个状态更新消息 |
| `App` 构造 / 析构 | 保存启动参数；离开生命周期时调用 `Shutdown` |
| `App::Run` | 创建设置窗口、托盘和系统通知，运行消息循环；返回退出码 |
| `WindowProc` | 系统回调入口，从窗口取回 `App` 指针，并将消息交给 `Handle` |
| `Handle` | 分派按钮、媒体回调、托盘、窗口、电源和定时器消息 |
| `Start` | 显示正常启动界面，读取上次视频或加载命令行视频；设置测试退出计时 |
| `Command` | 窗口和托盘共用的操作路由；修改手动暂停、全屏暂停偏好，或执行选择、重载、隐藏、退出 |
| `ShowSettings` | 显示或恢复已有设置窗口，并将键盘焦点放到选择视频按钮 |
| `ChooseVideo` | 打开系统文件选择器；选中后传路径给 `LoadVideo`，取消时保留当前状态 |
| `LoadVideo` | 清理旧播放资源，增加通知代次，挂载桌面并加载新视频；失败时停止并提示 |
| `UpdatePlaybackState` | 获取真实覆盖状态，将所有暂停原因和开关送给 `ShouldPlay`，驱动播放器与界面 |
| `RecoverDesktop` | Explorer 或显示环境变化后重建桌面和播放器，限制自动尝试次数 |
| `SavePath` | 将最近视频路径写为 UTF-8 临时文件，成功后替换正式文件 |
| `SavePreferences` | 保存全屏／最大化暂停开关；测试的 `--no-settings` 模式不写入 |
| `Tray` | 新建或更新托盘图标、状态提示，也刷新设置窗口的模型 |
| `Menu` | 创建托盘右键菜单，把选中的操作交给 `Command` |
| `Report` | 写日志、保留界面错误、显示托盘提示；限时测试时返回失败退出码 |
| `Log` | 向本地日志写时间与文字，文件超出大小限制后截断 |
| `TestTick` | 限时测试采样帧数，验证播放、暂停不增帧、恢复增帧，并自动结束 |
| `Shutdown` | 幂等清理：取消通知和定时器、停止播放器、销毁壁纸、移除托盘、关闭 MF |

### 设置窗口：settings.cpp

| 函数 | 职责 |
|---|---|
| `Create` | 创建中文标签、状态点、只读路径、进度条、按钮与复选框，并按系统主题套色 |
| `Add` | 创建一个原生子控件，返回它的窗口句柄 |
| `Fonts` | 按当前 DPI 创建字体，应用后释放旧字体 |
| `Layout` | 按窗口尺寸与 DPI 放置控件；未选视频时把“选择视频”放大为唯一主操作 |
| `SetText` | 文字变化时才更新控件，避免无意义的重复刷新 |
| `Update` | 从 `SettingsModel` 得到状态文字与状态点颜色、加载进度条显隐、按钮可用性和复选框状态 |
| `ApplyTheme` | 深浅色切换：重画画刷、DWM 深色标题栏、uxtheme 控件深色样式（序号 133/135，缺失时自动降级浅色） |
| `PaintDot` | 自绘状态点：绿=播放、琥珀=暂停、红=故障、灰=未就绪 |
| `PaintTextButton` | 自绘“退出程序”扁平文字按钮：弱化破坏性操作，保留焦点框 |
| `SystemUsesLightTheme` | 读注册表 AppsUseLightTheme，决定初始主题 |
| `FocusPrimary` | 让选择视频按钮获得键盘焦点 |
| `HandleMessage` | 处理尺寸、DPI、最小窗口限制、自绘、颜色与背景绘制；返回是否已处理 |
| 析构函数 | 释放自己创建的字体和画刷 |

### 桌面挂载：desktop.cpp

| 函数 | 职责 |
|---|---|
| `WallpaperProc` | 壁纸窗口回调，避免激活和拦截桌面输入 |
| `FindWorker` | 枚举 Explorer 窗口，查找图标层后方的 WorkerW |
| `PrimaryBounds` | 返回主显示器矩形 |
| `PrimaryCovered` | 检查不透明前台窗口是否覆盖主屏幕或其工作区 |
| `AttachToDesktop` | 建立 WorkerW 子窗口，失败返回 `false` |
| `CreatePreview` | 创建调试用普通播放窗口，不挂到桌面 |
| `Healthy` / `Window` | 查询宿主是否仍有效，或取出壁纸窗口句柄 |
| `Resize` | 将壁纸窗口调整到主显示器范围 |
| `Show` | 显示首帧就绪的壁纸，或隐藏失败的壁纸窗口 |
| `Destroy` | 只销毁自己创建的窗口，不销毁 Explorer 宿主 |

### 视频与渲染：player.cpp

| 函数 | 职责 |
|---|---|
| `MediaNotify::EventNotify` | 系统媒体回调，将关键事件投递到主线程；携带代次过滤旧事件 |
| `ValidateVideo` | 检查文件存在、扩展名和视频编码是否为 H.264 |
| `Initialize` | 选择主屏显示适配器，创建 D3D11、交换链、解码设备管理器、Media Engine 和渲染线程 |
| `LoadVideo` | 验证路径并设置媒体源；分配的 COM 字符串用后释放 |
| `SetPlaying` | 在互斥锁内调用播放或暂停，更新线程等待条件 |
| `HasVideo` / `MediaError` | 查询是否包含视频，以及媒体失败原因 |
| `RenderLoop` | 播放时按显示器同步等待；暂停时睡在条件变量上；出错通知主线程 |
| `RenderFrame` | 有新帧才裁剪、传到 GPU 后缓冲并提交显示，没有新帧就返回 |
| `Frames` / `AdapterName` | 返回已提交帧数或适配器名称，供测试和诊断使用 |
| `Shutdown` / 析构 | 通知渲染线程停止、等待线程退出，再释放媒体与 GPU 资源 |

`ShouldPlay` 是播放决策函数；`CenterCrop` 计算归一化裁剪矩形。`Check` 将失败的 `HRESULT` 转成异常，`HrError` 保存错误码和发生位置，`Describe` 生成诊断文字。测试程序的 `wmain` 生成 1080p 自有视频，测试的 `main` 验证播放策略与裁剪计算。

## 三个值得问“为什么”的地方

**为什么要挂载窗口？** 视频播放器通常创建普通应用窗口。动态桌面需要把窗口放在图标后方，并跟随主屏幕尺寸；这就是 `DesktopHost` 的职责。

**为什么不把每帧读回 CPU？** 1080p 的四字节像素画面一帧约 8 MB，30fps 就会产生约 240 MB/s 的单向复制量，还需要考虑同步成本。本项目直接向 GPU 表面传帧。是否硬件解码仍由系统与驱动决定。

**为什么暂停播放还要停止绘制？** 隐藏窗口不能保证解码停止；停止解码后，如果渲染线程还反复醒来提交同一帧，也会浪费资源。因此暂停同时改变播放器状态和渲染线程的等待条件。

下一次做决策时可以先问：桌面被遮住时继续播放，带来的视觉收益是什么？哪一种测试能证明资源确实下降？如何区分“请求硬解”和“观测到 GPU 解码活动”？
