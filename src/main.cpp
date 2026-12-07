#include "desktop.h"
#include "library.h"
#include "player.h"
#include "policy.h"
#include "settings.h"
#include "statefile.h"
#include "text.h"
#include "webhost.h"
#include "workshop.h"
#include "diag.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#include <powrprof.h>
#include <commctrl.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; } // NOMINMAX 下 gdiplus 头需要 min/max
#include <gdiplus.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
#include <chrono>
#include <mutex>

namespace fs = std::filesystem;
namespace {
constexpr UINT_PTR TIMER_STATE = 1, TIMER_HEALTH = 2, TIMER_TEST = 3, TIMER_LOAD = 4;
std::atomic<HWND> eventReceiver{};
std::atomic<bool> eventPending{};
using text::FromUtf8;
using text::Utf8;
void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG object, LONG, DWORD, DWORD) {
    if (event == EVENT_OBJECT_LOCATIONCHANGE && (object != OBJID_WINDOW || hwnd != GetForegroundWindow())) return;
    if (event >= EVENT_OBJECT_CREATE && object != OBJID_WINDOW) return;
    if (HWND target = eventReceiver.load(); target && !eventPending.exchange(true))
        PostMessageW(target, WM_STATE_CHANGED, 0, 0);
}
// 运行时绘制品牌图标：薄荷绿圆角方块 + 播放三角，省掉资源文件。
HICON MakeBrandIcon(UINT size) {
    if (!size) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(size);
    info.bmiHeader.biHeight = -static_cast<LONG>(size); // 负高度 = 自上而下
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    HDC screen = GetDC(nullptr);
    void* bits{};
    HBITMAP color = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC memory = color ? CreateCompatibleDC(screen) : nullptr;
    if (color && memory) {
        HGDIOBJ previous = SelectObject(memory, color);
        {
            Gdiplus::Graphics g(memory);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));
            const Gdiplus::REAL s = static_cast<Gdiplus::REAL>(size);
            const Gdiplus::REAL radius = s * 0.24f;
            Gdiplus::GraphicsPath round;
            round.AddArc(0.0f, 0.0f, radius, radius, 180.0f, 90.0f);
            round.AddArc(s - radius, 0.0f, radius, radius, 270.0f, 90.0f);
            round.AddArc(s - radius, s - radius, radius, radius, 0.0f, 90.0f);
            round.AddArc(0.0f, s - radius, radius, radius, 90.0f, 90.0f);
            round.CloseFigure();
            const Gdiplus::SolidBrush accent(Gdiplus::Color(255, 22, 112, 83));
            g.FillPath(&accent, &round);
            const Gdiplus::PointF play[]{Gdiplus::PointF(s * 0.40f, s * 0.27f),
                Gdiplus::PointF(s * 0.40f, s * 0.73f), Gdiplus::PointF(s * 0.74f, s * 0.5f)};
            const Gdiplus::SolidBrush paper(Gdiplus::Color(255, 246, 247, 243));
            g.FillPolygon(&paper, play, 3);
        }
        SelectObject(memory, previous);
    }
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    HICON icon{};
    if (color) {
        const size_t maskBytes = (static_cast<size_t>(size) * size + 7) / 8;
        std::vector<BYTE> zero(maskBytes, 0); // CreateBitmap 不传内容时结果未定义，显式给零
        if (HBITMAP mask = CreateBitmap(static_cast<int>(size), static_cast<int>(size), 1, 1, zero.data())) {
            ICONINFO description{};
            description.fIcon = TRUE;
            description.hbmMask = mask;
            description.hbmColor = color;
            icon = CreateIconIndirect(&description); // 复制位图内容，之后可安全删除
            DeleteObject(mask);
        }
        DeleteObject(color);
    }
    return icon;
}
struct Options {
    bool preview{}, noSettings{}, startPaused{}, smoke{}, showUi{};
    unsigned duration{};
    std::wstring video;
};
Options ParseOptions() {
    Options o;
    int count{};
    LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) throw HrError(E_INVALIDARG, "Parse command line");
    bool valid = true;
    for (int i = 1; i < count; ++i) {
        std::wstring arg = args[i];
        if (arg == L"--preview") o.preview = true;
        else if (arg == L"--no-settings") o.noSettings = true;
        else if (arg == L"--start-paused") o.startPaused = true;
        else if (arg == L"--show-ui") o.showUi = true;
        else if (arg == L"--smoke-test") { o.smoke = true; o.noSettings = true; o.duration = 14; }
        else if (arg == L"--video" && i + 1 < count) o.video = args[++i];
        else if (arg == L"--duration" && i + 1 < count) {
            wchar_t* end{};
            auto n = wcstoul(args[++i], &end, 10);
            if (!end || *end || n < 1 || n > 86400) valid = false;
            else o.duration = n;
        } else valid = false;
    }
    LocalFree(args);
    if (!valid || (o.smoke && (o.video.empty() || o.startPaused)))
        throw HrError(E_INVALIDARG, "Options: --video <MP4> --preview --no-settings --start-paused --duration <seconds> --smoke-test");
    return o;
}
// WebView2 回调排队到 UI 线程处理的事件：error=true 表示渲染失败，需要回退到 Wallpaper Engine。
struct WebEvent {
    bool error{};
    std::wstring text;
};
class App {
public:
    explicit App(Options options) : options_(std::move(options)) {}
    ~App() { try { Shutdown(); } catch (...) {} } // 析构函数里漏出异常会直接 terminate
    int Run(HINSTANCE instance);
private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);
    void Start();
    void ChooseVideo();
    void ChooseFromWorkshop();
    void OpenWithWebWallpaper(const WorkshopItem& item);
    void RestoreWallpaper(const std::string& bytes);
    void OpenWithWallpaperEngine(const WorkshopItem& item);
    void Notify(const std::wstring& message);
    void LoadVideo(const std::wstring& path);
    void UpdatePlaybackState();
    // 只重置"这张壁纸"相关的字段，保留系统原因（锁屏/息屏/睡眠）和用户的
    // 手动暂停。整块 state_ = PlaybackState{} 会把 --start-paused 和锁屏状态一起
    // 抹掉（INVARIANTS C4）。
    void ResetWallpaperState();
    void RecoverDesktop(bool force);
    void Tray(bool add);
    void Menu();
    void Report(const std::wstring& message);
    void Log(const std::wstring& message);
    void SavePath();
    void SavePreferences();
    void ShowSettings();
    void Command(UINT id);
    void TestTick();
    void QueueWebEvent(bool error, const std::wstring& text);
    void Shutdown();
    Options options_;
    HINSTANCE instance_{};
    HWND controller_{};
    SettingsView settings_;
    DesktopHost desktop_;
    WebWallpaper web_;
    bool webMode_{};
    WorkshopItem webItem_{}; // 回退到 Wallpaper Engine 时要用它重建壁纸信息
    std::wstring webKind_, webProject_, webTitle_;
    std::mutex webEventMutex_;          // WebView2 回调与 UI 线程之间传递事件
    std::vector<WebEvent> webEvents_;
    Player player_;
    PlaybackState state_;
    bool active_{}, shuttingDown_{}, choosing_{}, trayAdded_{}, mediaStarted_{};
    bool pauseCovered_{true};
    std::wstring lastError_;
    HPOWERNOTIFY power_{};
    std::vector<HWINEVENTHOOK> hooks_;
    UINT taskbarCreated_{};
    unsigned generation_{}, ticks_{}, recoveryAttempts_{};
    uint64_t pauseFrames_{};
    int exitCode_{};
    ULONG_PTR gdiplusToken_{};
    HICON smallIcon_{}, bigIcon_{};
    std::wstring video_;
    fs::path directory_;
    std::chrono::steady_clock::time_point testStart_{};
};
void App::Log(const std::wstring& message) {
    if (directory_.empty()) return;
    std::error_code ec;
    const auto file = directory_ / L"engine.log";
    const bool truncate = fs::exists(file, ec) && fs::file_size(file, ec) > 1024 * 1024;
    std::ofstream out(file, truncate ? std::ios::trunc : std::ios::app);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char stamp[64]{};
    sprintf_s(stamp, "%04u-%02u-%02u %02u:%02u:%02u ", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    out << stamp << Utf8(message) << '\n';
}
void App::Report(const std::wstring& message) {
    lastError_ = message;
    Log(L"ERROR " + message);
    if (options_.duration || options_.smoke) {
        exitCode_ = 1;
        PostMessageW(controller_, WM_CLOSE, 0, 0);
        return;
    }
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd = controller_;
    icon.uID = 1;
    icon.uFlags = NIF_INFO;
    icon.dwInfoFlags = NIIF_WARNING;
    wcscpy_s(icon.szInfoTitle, L"轻量动态壁纸");
    wcsncpy_s(icon.szInfo, message.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &icon);
    settings_.Update({video_, lastError_, state_, active_, pauseCovered_, webMode_});
}
void App::Tray(bool add) {
    settings_.Update({video_, lastError_, state_, active_, pauseCovered_, webMode_});
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd = controller_;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    icon.uCallbackMessage = WM_TRAY;
    icon.hIcon = smallIcon_ ? smallIcon_ : LoadIconW(nullptr, IDI_APPLICATION);
    const wchar_t* status = state_.failed ? L"出现问题，请重新选择视频" :
        active_ ? L"正在播放" : state_.manualPause ? L"手动暂停" :
        video_.empty() ? L"请选择视频" : !state_.loaded ? L"正在加载" : L"自动暂停";
    const std::wstring tip = std::wstring(L"轻量动态壁纸 · ") + status;
    wcsncpy_s(icon.szTip, tip.c_str(), _TRUNCATE);
    if (Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &icon)) trayAdded_ = true;
    if (add) { icon.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &icon); }
}
void App::Menu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_SHOW_SETTINGS, L"打开设置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_CHOOSE, L"选择视频…");
    AppendMenuW(menu, MF_STRING, ID_CHOOSE_LIBRARY, L"从壁纸引擎库选择…");
    AppendMenuW(menu, MF_STRING | (video_.empty() ? MF_GRAYED : 0), ID_PAUSE,
                state_.manualPause ? L"继续播放" : L"暂停播放");
    AppendMenuW(menu, MF_STRING | (pauseCovered_ ? MF_CHECKED : 0), ID_PAUSE_COVERED,
                L"全屏／最大化时自动暂停");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_EXIT, L"退出");
    POINT point{};
    GetCursorPos(&point);
    SetForegroundWindow(controller_);
    const UINT choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                      point.x, point.y, 0, controller_, nullptr);
    DestroyMenu(menu);
    PostMessageW(controller_, WM_NULL, 0, 0);
    if (choice == ID_PAUSE_COVERED) {
        // 菜单里没有复选框控件可读，直接取反；设置窗口随后由 Update 同步勾选状态。
        pauseCovered_ = !pauseCovered_;
        UpdatePlaybackState();
        SavePreferences();
        return;
    }
    Command(choice);
}
void App::ShowSettings() {
    settings_.Update({video_, lastError_, state_, active_, pauseCovered_, webMode_});
    ShowWindow(controller_, IsIconic(controller_) ? SW_RESTORE : SW_SHOW);
    // 首次 ShowWindow 可能采用启动器传入的 SW_HIDE；显式打开设置时必须确保可见。
    if (!IsWindowVisible(controller_)) ShowWindow(controller_, SW_SHOW);
    SetForegroundWindow(controller_);
    settings_.FocusPrimary();
}
void App::Command(UINT id) {
    if (id == ID_SHOW_SETTINGS) ShowSettings();
    else if (id == ID_CHOOSE) ChooseVideo();
    else if (id == ID_CHOOSE_LIBRARY) ChooseFromWorkshop();
    else if (id == ID_PAUSE && state_.loaded && !state_.failed) {
        state_.manualPause = !state_.manualPause;
        UpdatePlaybackState();
} else if (id == ID_RELOAD && webMode_) {
        web_.Reload();
    } else if (id == ID_RELOAD && !video_.empty()) {
        const auto path = video_;
        LoadVideo(path);
    } else if (id == ID_PAUSE_COVERED) {
        pauseCovered_ = SendDlgItemMessageW(controller_, ID_PAUSE_COVERED, BM_GETCHECK, 0, 0) == BST_CHECKED;
        UpdatePlaybackState();
        SavePreferences();
    } else if (id == ID_HIDE_SETTINGS) ShowWindow(controller_, SW_HIDE);
    else if (id == ID_EXIT) {
        Shutdown();
        DestroyWindow(controller_);
    }
}
void App::ChooseVideo() {
    if (choosing_) return;
    choosing_ = true;
    ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(hr)) {
        const COMDLG_FILTERSPEC filter[]{ {L"H.264 视频 (*.mp4)", L"*.mp4"} };
        dialog->SetFileTypes(1, filter);
        dialog->SetOptions(FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        dialog->SetTitle(L"选择动态壁纸视频（H.264 MP4）");
        hr = dialog->Show(controller_);
        if (SUCCEEDED(hr)) {
            ComPtr<IShellItem> item;
            hr = dialog->GetResult(&item);
            PWSTR path{};
            if (SUCCEEDED(hr)) hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
            if (SUCCEEDED(hr)) {
                std::wstring selected = path;
                CoTaskMemFree(path);
                choosing_ = false;
                LoadVideo(selected);
                return;
            }
        }
    }
    choosing_ = false;
    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED)) Report(L"无法打开文件选择器。" + Describe(HrError(hr, "Choose video")));
}
void App::ChooseFromWorkshop() {
    if (choosing_) return;
    choosing_ = true;
    try {
        std::vector<WorkshopItem> items = LoadWorkshopVideos();
        if (items.empty()) {
            choosing_ = false;
            Report(L"没有找到壁纸引擎的创意工坊壁纸。请确认 Steam 已安装，并且订阅过壁纸。");
            return;
        }
        WorkshopItem picked;
        const bool accepted = ShowWorkshopLibrary(controller_, items, picked);
        choosing_ = false;
        if (!accepted) return;

        if (picked.kind == WorkshopKind::Video) {
            Log(L"Workshop pick (video): " + picked.video);
            LoadVideo(picked.video);
        } else {
            OpenWithWebWallpaper(picked);
        }
    } catch (const HrError& e) {
        choosing_ = false;
        Report(L"读取壁纸引擎库失败。" + Describe(e));
    } catch (const std::exception&) {
        choosing_ = false;
        Report(L"读取壁纸引擎库失败。请检查 Steam 目录是否可访问。");
    }
}
void App::OpenWithWebWallpaper(const WorkshopItem& item) {
    const fs::path project(item.project);
    const std::wstring id = project.parent_path().filename().wstring();
    const std::wstring root = project.parent_path().parent_path().wstring();
    auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(controller_, GWLP_HINSTANCE));

    // WebView2 的回调可能来自它自己的线程，也不在 WindowProc 的保护范围内：这里只排队 +
    // PostMessage 回 UI 线程，真正的重活（Report / 回退 / 存盘）留给 Handle 处理。
    webItem_ = item;
    const bool started = web_.Play(
        instance, root, id,
        [this](const std::wstring& error) { QueueWebEvent(true, error); },
        [this](const std::wstring& message) { QueueWebEvent(false, message); });
    if (!started) {
        OpenWithWallpaperEngine(item);
        return;
    }

    // 让位：停掉自己的 D3D11 画面，避免两层壁纸叠在一起。
    // 必须先让旧播放器的事件失效：Media Engine 在 Shutdown 期间可能仍投递
    // WM_MEDIA/WM_RENDER_ERROR，它们的 lp 还是旧 generation_，若不自增就会被
    // 当成"当前视频出错"，把刚启动的场景壁纸打成 failed 并暂停（INVARIANTS C3）。
    ++generation_;
    player_.Shutdown();
    desktop_.Show(false);
    desktop_.Destroy();
    webMode_ = true;
    webKind_ = item.kind == WorkshopKind::Web ? L"web" : L"scene";
    webProject_ = item.project;
    webTitle_ = item.title;
    video_ = (item.kind == WorkshopKind::Web ? L"网页壁纸：" : L"场景壁纸：") + item.title; // 设置窗口里显示用
    ResetWallpaperState();
    state_.loaded = true;
    active_ = false;
    SavePath(); // 记住这张壁纸，重启后自动恢复
    Log(L"WebWallGL scene: " + item.project);
    Notify(L"正在用内置 WebGL 引擎渲染：" + item.title);
}
void App::OpenWithWallpaperEngine(const WorkshopItem& item) {
    const std::wstring engine = FindWallpaperEngine();
    if (engine.empty()) {
        Report(L"没找到 Wallpaper Engine（wallpaper64.exe）。scene / web 壁纸只能由它来渲染。");
        return;
    }
    if (!SteamRunning()) {
        Report(L"scene / web 壁纸要交给 Wallpaper Engine 渲染，请先把 Steam 启动到后台（不必打开界面），再试一次。");
        return;
    }
    if (!LaunchWallpaperEngine(engine, item.project)) {
        Report(L"调用 Wallpaper Engine 失败，请确认它本身能正常启动。");
        return;
    }
    // 让位：停掉自己的渲染，避免两层壁纸叠在一起。
    ++generation_; // 同上：让旧播放器的迟到事件失效
    player_.Shutdown();
    desktop_.Destroy();
    webMode_ = false;
    video_.clear();
    ResetWallpaperState();
    active_ = false;
    Log(L"Delegated to Wallpaper Engine: " + item.project);
    Notify(L"已交给 Wallpaper Engine 渲染：" + item.title);
}
void App::Notify(const std::wstring& message) {
    Log(L"INFO " + message);
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd = controller_;
    icon.uID = 1;
    icon.uFlags = NIF_INFO;
    icon.dwInfoFlags = NIIF_INFO;
    wcscpy_s(icon.szInfoTitle, L"轻量动态壁纸");
    wcsncpy_s(icon.szInfo, message.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &icon);
    Tray(false);
}
void App::SavePath() {
    if (options_.noSettings) return;
    const std::string bytes = FormatSavedWallpaper(webMode_ ? webKind_ : L"video",
                                                   webMode_ ? webProject_ : video_,
                                                   webMode_ ? webTitle_ : L"");
    const auto temp = directory_ / L"video.tmp";
    const auto target = directory_ / L"video.txt";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            Report(L"壁纸已显示，但无法保存上次使用的壁纸。");
            return;
        }
    }
    // 杀毒/索引服务偶尔会短暂占着文件，重试几次，再退化成直接覆盖写。
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
        Sleep(60);
    }
    {
        std::ofstream direct(target, std::ios::binary | std::ios::trunc);
        direct.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        direct.flush();
        if (direct) { std::error_code ignored; fs::remove(temp, ignored); return; }
    }
    Log(L"WARN 无法保存上次使用的壁纸（文件被占用）");
}
void App::RestoreWallpaper(const std::string& bytes) {
    // 解析是纯函数（src/statefile.h），畸形文件、旧格式、CRLF 都有属性测试兜着。
    const SavedWallpaper saved = ParseSavedWallpaper(bytes);
    if (saved.path.empty()) return; // 没记住、或文件被改坏了：安静地不动
    if (saved.scene()) {
        std::error_code ec;
        if (!fs::is_regular_file(saved.path, ec)) return; // 壁纸被删了就安静地不动
        WorkshopItem item;
        item.kind = saved.kind == L"web" ? WorkshopKind::Web : WorkshopKind::Scene;
        item.project = saved.path;
        item.title = saved.title.empty() ? fs::path(saved.path).parent_path().filename().wstring() : saved.title;
        OpenWithWebWallpaper(item);
        return;
    }
    LoadVideo(saved.path);
}

void App::SavePreferences() {
    if (options_.noSettings) return;
    const auto file = directory_ / L"settings.ini";
    if (!WritePrivateProfileStringW(L"Playback", L"PauseWhenCovered", pauseCovered_ ? L"1" : L"0", file.c_str()))
        Report(L"开关已生效，但无法保存设置。请检查设置目录的写入权限。");
}
void App::ResetWallpaperState() {
    // 实现是 policy.h 里的纯函数，有属性测试（I6）守着：只清壁纸相关字段，
    // 保留手动暂停 / 锁屏 / 息屏 / 睡眠这些与壁纸无关的外部原因。
    state_ = ::ResetWallpaperState(state_);
}
void App::LoadVideo(const std::wstring& path) {
    web_.Stop();   // 换回视频时收掉 WebView2 壁纸
    webMode_ = false;
    KillTimer(controller_, TIMER_LOAD);
    ++generation_; // 旧视频的异步通知到达时会被忽略。
    player_.Shutdown();
    active_ = false;
    desktop_.Show(false);
    ResetWallpaperState(); // 只清壁纸相关字段，保留手动暂停/锁屏/息屏
    lastError_.clear();
    video_ = path;
    recoveryAttempts_ = 0;
    try {
        if (!desktop_.Healthy()) {
            state_.attached = options_.preview ? desktop_.CreatePreview(instance_) : desktop_.AttachToDesktop(instance_);
        } else state_.attached = true;
        if (!state_.attached) throw HrError(E_FAIL, "Attach to Explorer WorkerW");
        player_.Initialize(desktop_.Window(), controller_, generation_);
        player_.LoadVideo(video_);
        Log(L"Video loading; adapter=" + player_.AdapterName() + L"; hardware decoding requested (not verified)");
        SetTimer(controller_, TIMER_LOAD, 20000, nullptr);
    } catch (const HrError& e) {
        state_.failed = true;
        player_.Shutdown();
        Report(L"无法播放。请检查文件是否存在、是否为 H.264 MP4，或重新选择视频。\n" + Describe(e));
    }
    Tray(false);
}
void App::UpdatePlaybackState() {
    if (webMode_) {
        // scene / web 壁纸：暂停就是让 WebView2 停渲染，跟播放器无关。
        state_.attached = web_.Ready();
        state_.covered = !options_.preview && PrimaryCovered(nullptr, controller_);
        const bool wanted = ShouldPlay(state_, pauseCovered_);
        if (wanted != active_) {
            web_.SetPaused(!wanted);
            active_ = wanted;
            Log(std::wstring(active_ ? L"PLAY" : L"PAUSE") + L" web=1 manual=" + std::to_wstring(state_.manualPause) +
                L" locked=" + std::to_wstring(state_.locked) + L" displayOff=" + std::to_wstring(state_.displayOff) +
                L" covered=" + std::to_wstring(state_.covered));
        }
        Tray(false);
        return;
    }
    state_.attached = desktop_.Healthy();
    state_.covered = !options_.preview && PrimaryCovered(desktop_.Window(), controller_);
    const bool wanted = ShouldPlay(state_, pauseCovered_);
    if (wanted != active_) {
        try {
            player_.SetPlaying(wanted);
            active_ = wanted;
            Log(std::wstring(active_ ? L"PLAY" : L"PAUSE") + L" manual=" + std::to_wstring(state_.manualPause) +
                L" locked=" + std::to_wstring(state_.locked) + L" displayOff=" + std::to_wstring(state_.displayOff) +
                L" covered=" + std::to_wstring(state_.covered) + L" frames=" + std::to_wstring(player_.Frames()));
        } catch (const HrError& e) {
            state_.failed = true;
            active_ = false;
            player_.Shutdown();
            desktop_.Show(false);
            Report(Describe(e));
        }
    }
    Tray(false);

}
void App::RecoverDesktop(bool force) {
    if (webMode_) return;
    if (options_.preview || video_.empty() || state_.suspended || state_.locked || state_.displayOff) return;
    if (!force && desktop_.Healthy()) return;
    if (!force && recoveryAttempts_ >= 3) return;
    const auto tries = recoveryAttempts_ + 1;
    const std::wstring path = video_;
    Log(L"Recreating desktop and player");
    player_.Shutdown();
    desktop_.Destroy();
    LoadVideo(path);
    recoveryAttempts_ = tries;
}
void App::TestTick() {
    ++ticks_;
    Log(L"METRIC frames=" + std::to_wstring(player_.Frames()) + L" active=" + std::to_wstring(active_));
    if (options_.smoke && ticks_ == 4) {
        if (player_.Frames() < 5) { exitCode_ = 2; Log(L"FAIL: no video frames before pause"); }
        state_.manualPause = true;
        UpdatePlaybackState();
        pauseFrames_ = player_.Frames();
    }
    if (options_.smoke && ticks_ == 7) {
        if (player_.Frames() != pauseFrames_) { exitCode_ = 3; Log(L"FAIL: frames advanced while paused"); }
        state_.manualPause = false;
        UpdatePlaybackState();
    }
    const auto elapsed = std::chrono::steady_clock::now() - testStart_;
    if (elapsed >= std::chrono::seconds(options_.duration)) {
        if (options_.smoke && player_.Frames() <= pauseFrames_ + 5) { exitCode_ = 4; Log(L"FAIL: playback did not resume"); }
        if (options_.smoke) Log(exitCode_ ? L"SMOKE FAIL" : L"SMOKE PASS: render / pause / resume");
        // 分项耗时：回答"帧率上不去卡在哪一步"，而不是靠外部 CPU 采样猜。
        const auto p = player_.SnapshotProfile();
        const auto perTick = [&](double total) { return p.ticks ? total / static_cast<double>(p.ticks) : 0.0; };
        wchar_t line[320]{};
        swprintf_s(line,
            L"PROFILE ticks=%llu skipped=%llu noFrame=%llu transfers=%llu occluded=%llu frames=%llu "
            L"vblank_us=%.0f tick_us=%.1f transfer_us=%.1f present_us=%.1f",
            static_cast<unsigned long long>(p.ticks), static_cast<unsigned long long>(p.skipped),
            static_cast<unsigned long long>(p.noFrame), static_cast<unsigned long long>(p.transfers),
            static_cast<unsigned long long>(p.occluded), static_cast<unsigned long long>(player_.Frames()),
            perTick(p.vblankUs), perTick(p.tickUs), perTick(p.transferUs), perTick(p.presentUs));
        Log(line);
        PostMessageW(controller_, WM_CLOSE, 0, 0);
    }
}
void App::Start() {
    if (!options_.duration || options_.showUi) ShowSettings();
    if (options_.duration) {
        testStart_ = std::chrono::steady_clock::now();
        SetTimer(controller_, TIMER_TEST, 1000, nullptr);
    }
    if (!options_.video.empty()) LoadVideo(fs::absolute(options_.video).wstring());
    else if (!options_.noSettings) {
        const auto config = directory_ / L"video.txt";
        std::error_code ec;
        if (fs::exists(config, ec) && fs::file_size(config, ec) < 128 * 1024) {
            std::ifstream in(config, std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(in)), {});
            RestoreWallpaper(bytes);
        }
    }
    Tray(false);
}
LRESULT CALLBACK App::WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->controller_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    try { return self->Handle(msg, wp, lp); }
    catch (const std::exception&) {
        try {
            self->state_.failed = true;
            self->active_ = false;
            self->player_.Shutdown();
            self->desktop_.Show(false);
            self->Report(L"操作失败，已停止播放。请重新选择视频。");
        } catch (...) {
            diag::Mark(L"ERROR", L"错误处理自身抛出异常");
        }
        return 0;
    } catch (...) {
        try {
            self->state_.failed = true;
            self->active_ = false;
            self->Report(L"操作失败，已停止播放。请重新选择视频。");
        } catch (...) {
            diag::Mark(L"ERROR", L"错误处理自身抛出异常");
        }
        return 0;
    }
}
LRESULT App::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    diag::SetStage(diag::MessageHandler);
    if (taskbarCreated_ && msg == taskbarCreated_) { Tray(true); RecoverDesktop(true); return 0; }
    LRESULT viewResult{};
    if (settings_.HandleMessage(msg, wp, lp, viewResult)) return viewResult;
    switch (msg) {
    case WM_CREATE: settings_.Create(controller_); return 0;
    case WM_SHOW_SETTINGS: ShowSettings(); return 0;
    case WM_COMMAND: Command(LOWORD(wp)); return 0;
    case WM_START: Start(); return 0;
    case WM_WEB_EVENT: {
        // 网页壁纸的异步结果统一在这里处理：本函数外有 try/catch，异常不会直接结束进程。
        std::vector<WebEvent> events;
        {
            std::lock_guard lock(webEventMutex_);
            events.swap(webEvents_);
        }
        for (const auto& event : events) {
            if (!webMode_) {
                // 不在网页壁纸模式时收到的事件：记录下来，并确保失败的那次会话真的收掉了。
                // 只记日志不 Stop，会让失败的 WebView2 surface 一直挂着（INVARIANTS C6）。
                Log(L"WEB (已忽略，当前不在网页壁纸模式) " + event.text);
                if (event.error) web_.Stop();
                continue;
            }
            if (event.error) {
                Report(L"内置 WebGL 渲染失败：" + event.text + L"，已回退到 Wallpaper Engine。");
                web_.Stop();
                webMode_ = false;
                ResetWallpaperState();
                active_ = false;
                OpenWithWallpaperEngine(webItem_);
            } else {
                Log(L"WEB " + event.text);
                if (event.text.find(L"\"ready\"") != std::wstring::npos) UpdatePlaybackState();
            }
        }
        return 0;
    }
    case WM_TRAY:
        if (LOWORD(lp) == WM_CONTEXTMENU) Menu();
        else if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) ShowSettings();
        return 0;
    case WM_MEDIA:
        if (static_cast<unsigned>(lp) != generation_ || shuttingDown_ || state_.failed) return 0;
        if (wp == MF_MEDIA_ENGINE_EVENT_CANPLAY) {
            KillTimer(controller_, TIMER_LOAD);
            if (!player_.HasVideo()) throw HrError(MF_E_INVALIDMEDIATYPE, "No video stream");
            const bool first = !state_.loaded;
            state_.loaded = true;
            if (first) SavePath();
            UpdatePlaybackState();
        } else if (wp == MF_MEDIA_ENGINE_EVENT_ERROR) {
            KillTimer(controller_, TIMER_LOAD);
            const auto error = player_.MediaError();
            state_.failed = true;
            active_ = false;
            player_.Shutdown();
            desktop_.Show(false);
            Report(L"视频解码失败，请选择其他 H.264 MP4。" + Describe(HrError(error, "Media Engine")));
            Tray(false);
        }
        return 0;
    case WM_FIRST_FRAME:
        if (static_cast<unsigned>(lp) == generation_ && !state_.failed) desktop_.Show(true);
        return 0;
    case WM_RENDER_ERROR:
        if (static_cast<unsigned>(lp) != generation_) return 0;
        state_.failed = true;
        active_ = false;
        player_.Shutdown();
        desktop_.Show(false);
        Report(L"显示设备发生变化或绘制失败。请重新选择视频。" + Describe(HrError(static_cast<HRESULT>(wp), "Render video")));
        Tray(false);
        return 0;
    case WM_STATE_CHANGED:
        // 一次只挂一个定时器；拖动窗口产生的大量事件合并到 150ms 内处理。
        SetTimer(controller_, TIMER_STATE, 150, nullptr);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_STATE) {
            KillTimer(controller_, TIMER_STATE);
            eventPending = false;
            UpdatePlaybackState();
        } else if (wp == TIMER_HEALTH) {
            RecoverDesktop(false);
            UpdatePlaybackState();
        } else if (wp == TIMER_TEST) TestTick();
        else if (wp == TIMER_LOAD) {
            KillTimer(controller_, TIMER_LOAD);
            state_.failed = true;
            active_ = false;
            player_.Shutdown();
            desktop_.Show(false);
            Report(L"视频加载超时，请选择其他 H.264 MP4。");
            Tray(false);
        }
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK || wp == WTS_CONSOLE_DISCONNECT || wp == WTS_REMOTE_DISCONNECT) state_.locked = true;
        if (wp == WTS_SESSION_UNLOCK || wp == WTS_CONSOLE_CONNECT || wp == WTS_REMOTE_CONNECT) state_.locked = false;
        UpdatePlaybackState();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE) {
            auto setting = reinterpret_cast<POWERBROADCAST_SETTING*>(lp);
            if (setting && setting->PowerSetting == GUID_CONSOLE_DISPLAY_STATE && setting->DataLength >= sizeof(DWORD)) {
                DWORD value{};
                memcpy(&value, setting->Data, sizeof(value));
                state_.displayOff = value == 0;
            }
        } else if (wp == PBT_APMSUSPEND) state_.suspended = true;
        else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            state_.suspended = false;
            RecoverDesktop(true);
        }
        UpdatePlaybackState();
        return TRUE;
    case WM_DISPLAYCHANGE:
        web_.Resize();
        if (options_.preview) desktop_.Resize();
        else RecoverDesktop(true);
        return 0;
    case WM_SETTINGCHANGE:
        // 系统深浅色切换时（"ImmersiveColorSet"）同步整个设置窗口的主题。
        if (lp && !lstrcmpW(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet"))
            settings_.ApplyTheme(!SystemUsesLightTheme());
        return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp) { Shutdown(); PostQuitMessage(exitCode_); }
        return 0;
    case WM_CLOSE:
        if (!options_.duration && !shuttingDown_) {
            ShowWindow(controller_, SW_HIDE);
            return 0;
        }
        Shutdown();
        DestroyWindow(controller_);
        return 0;
    case WM_DESTROY: PostQuitMessage(exitCode_); return 0;
    }
    return DefWindowProcW(controller_, msg, wp, lp);
}
int App::Run(HINSTANCE instance) {
    instance_ = instance;
    state_.manualPause = options_.startPaused;
    PWSTR local{};
    Check(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &local), "Find settings directory");
    directory_ = fs::path(local) / L"LiteWallpaper";
    CoTaskMemFree(local);
    fs::create_directories(directory_);
    diag::LogDirectory() = directory_.wstring(); // 崩溃与 terminate 也写进同一个 engine.log
    if (!options_.noSettings) {
        // GetPrivateProfileIntW 对非数字值（被改坏的 ini）返回 0 而不是默认值，
        // 那会静默关掉"全屏时暂停"（INVARIANTS C11）。先读成字符串，只认 "0"/"1"。
        wchar_t raw[16]{};
        const auto file = (directory_ / L"settings.ini").wstring();
        GetPrivateProfileStringW(L"Playback", L"PauseWhenCovered", L"1", raw, 16, file.c_str());
        pauseCovered_ = !(raw[0] == L'0' && raw[1] == L'\0');
    }
    Log(L"START preview=" + std::to_wstring(options_.preview));
    Check(MFStartup(MF_VERSION), "Start Media Foundation");
    mediaStarted_ = true;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS}; // 进度条控件
    InitCommonControlsEx(&controls);
    Gdiplus::GdiplusStartupInput gdiplusInput;
    if (Gdiplus::GdiplusStartup(&gdiplusToken_, &gdiplusInput, nullptr) != Gdiplus::Ok)
        gdiplusToken_ = 0; // 初始化失败则退回系统默认图标
    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"LiteWallpaper.Controller";
    RegisterClassW(&wc);
    const UINT dpi = GetDpiForSystem();
    RECT bounds{0, 0, MulDiv(660, dpi, 96), MulDiv(700, dpi, 96)};
    AdjustWindowRectExForDpi(&bounds, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"轻量动态壁纸", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
                         nullptr, nullptr, instance, this))
        throw HrError(HRESULT_FROM_WIN32(GetLastError()), "Create controller window");
    if (gdiplusToken_) {
        smallIcon_ = MakeBrandIcon(static_cast<UINT>(GetSystemMetrics(SM_CXSMICON)));
        bigIcon_ = MakeBrandIcon(static_cast<UINT>(GetSystemMetrics(SM_CXICON)));
        if (smallIcon_) SendMessageW(controller_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon_));
        if (bigIcon_) SendMessageW(controller_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon_));
    }
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    Tray(true);
    if (!trayAdded_) throw HrError(E_FAIL, "Create tray icon");
    if (!WTSRegisterSessionNotification(controller_, NOTIFY_FOR_THIS_SESSION))
        Log(L"WARNING session notifications unavailable");
    power_ = RegisterPowerSettingNotification(controller_, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!power_) Log(L"WARNING display power notifications unavailable");
    eventReceiver = controller_;
    for (const auto pair : {std::pair<DWORD,DWORD>{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE},
        {EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE}}) {
        if (auto hook = SetWinEventHook(pair.first, pair.second, nullptr, WindowEvent, 0, 0,
                                       WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS)) hooks_.push_back(hook);
    }
    SetTimer(controller_, TIMER_HEALTH, 5000, nullptr); // 只检查桌面宿主与状态，不驱动渲染。
    PostMessageW(controller_, WM_START, 0, 0);
    diag::SetStage(diag::MessageLoop);
    MSG msg{};
    int result;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (IsWindowVisible(controller_) && IsDialogMessageW(controller_, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (gdiplusToken_) { Gdiplus::GdiplusShutdown(gdiplusToken_); gdiplusToken_ = 0; }
    if (smallIcon_) { DestroyIcon(smallIcon_); smallIcon_ = nullptr; }
    if (bigIcon_) { DestroyIcon(bigIcon_); bigIcon_ = nullptr; }
    return result < 0 ? 1 : exitCode_;
}
void App::QueueWebEvent(bool error, const std::wstring& text) {
    {
        std::lock_guard lock(webEventMutex_);
        if (webEvents_.size() >= 32) return; // 页面连续报错时丢掉多余的，别把界面拖垮
        webEvents_.push_back(WebEvent{error, text});
    }
    if (controller_) PostMessageW(controller_, WM_WEB_EVENT, 0, 0);
}
void App::Shutdown() {
    diag::SetStage(diag::Shutdown);
    // web_.Stop() 会同步回调 WebView2 的 Close()，失败时不能让它把进程带走。
    try {
        web_.Stop();
    } catch (const std::exception& e) {
        diag::Mark(L"WARN", L"停止网页壁纸失败: " + text::FromUtf8(e.what()));
    } catch (...) {
        diag::Mark(L"WARN", L"停止网页壁纸失败");
    }
    if (shuttingDown_) return;
    shuttingDown_ = true;
    eventReceiver = nullptr;
    for (auto hook : hooks_) UnhookWinEvent(hook);
    hooks_.clear();
    if (controller_) {
        for (auto timer : {TIMER_STATE, TIMER_HEALTH, TIMER_TEST, TIMER_LOAD}) KillTimer(controller_, timer);
        WTSUnRegisterSessionNotification(controller_);
    }
    if (power_) { UnregisterPowerSettingNotification(power_); power_ = nullptr; }
    Log(L"STOP frames=" + std::to_wstring(player_.Frames()) + L" exit=" + std::to_wstring(exitCode_));
    player_.Shutdown();
    desktop_.Destroy();
    if (trayAdded_) {
        NOTIFYICONDATAW icon{sizeof(icon)};
        icon.hWnd = controller_;
        icon.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &icon);
        trayAdded_ = false;
    }
    if (mediaStarted_) { MFShutdown(); mediaStarted_ = false; }
}
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // 先装崩溃记录：之后任何异常（含无处捕获的 terminate）都会在 engine.log 留一行。
    diag::InstallHandlers();
    HANDLE singleton = CreateMutexW(nullptr, FALSE, L"Local\\LiteWallpaper.v1");
    if (!singleton) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND window = FindWindowW(L"LiteWallpaper.Controller", nullptr)) {
            DWORD process{};
            GetWindowThreadProcessId(window, &process);
            AllowSetForegroundWindow(process);
            PostMessageW(window, WM_SHOW_SETTINGS, 0, 0);
        }
        CloseHandle(singleton);
        return 0;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int code = 1;
    try {
        Check(com, "Initialize COM");
        App app(ParseOptions());
        code = app.Run(instance);
    } catch (const HrError& e) {
        MessageBoxW(nullptr, Describe(e).c_str(), L"轻量动态壁纸：启动失败", MB_OK | MB_ICONERROR);
    } catch (const std::exception&) {
        MessageBoxW(nullptr, L"无法启动，请检查本地设置目录是否可写。", L"轻量动态壁纸", MB_OK | MB_ICONERROR);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    CloseHandle(singleton);
    return code;
}