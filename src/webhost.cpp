#include "webhost.h"
#include "diag.h"
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <shlobj.h>
#include <string>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {
constexpr const wchar_t* kClassName = L"LiteWallpaper.WebSurface";
constexpr const wchar_t* kAppHost = L"app.local";
constexpr const wchar_t* kWallpaperHost = L"wallpaper.local";

struct WorkerSearch {
    HWND worker{};
    DWORD explorer{};
};

BOOL CALLBACK FindWorkerProc(HWND top, LPARAM data) {
    auto& found = *reinterpret_cast<WorkerSearch*>(data);
    if (!FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;
    HWND next = top;
    while ((next = FindWindowExW(nullptr, next, L"WorkerW", nullptr))) {
        DWORD pid{};
        GetWindowThreadProcessId(next, &pid);
        if (pid == found.explorer && !FindWindowExW(next, nullptr, L"SHELLDLL_DefView", nullptr)) {
            found.worker = next;
            return FALSE;
        }
    }
    return TRUE;
}

HWND FindWallpaperWorker() {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;

    WorkerSearch search;
    GetWindowThreadProcessId(progman, &search.explorer);
    EnumWindows(FindWorkerProc, reinterpret_cast<LPARAM>(&search));
    if (search.worker) return search.worker; // 已有现成的就复用，别再让 Explorer 新建

    // 0x052C 会让 Explorer 生成一个图标后面的 WorkerW；每发一次就多一个窗口，所以每个进程只发一次。
    static bool triggered = false;
    if (!triggered) {
        DWORD_PTR ignored{};
        SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_ABORTIFHUNG, 1000, &ignored);
        triggered = true;
    }
    search.worker = nullptr;
    GetWindowThreadProcessId(progman, &search.explorer);
    EnumWindows(FindWorkerProc, reinterpret_cast<LPARAM>(&search));
    return search.worker;
}

RECT PrimaryBounds() {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    return info.rcMonitor;
}

std::wstring WebRoot() {
    wchar_t module[MAX_PATH]{};
    GetModuleFileNameW(nullptr, module, MAX_PATH);
    return (fs::path(module).parent_path() / L"web").wstring();
}

std::wstring UserDataFolder() {
    PWSTR local{};
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &local))) {
        path = (fs::path(local) / L"LiteWallpaper" / L"WebView2").wstring();
        CoTaskMemFree(local);
    } else {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        path = (fs::path(temp) / L"LiteWallpaper.WebView2").wstring();
    }
    std::error_code ec;
    fs::create_directories(path, ec);
    return path;
}

constexpr UINT_PTR kWatchdogTimer = 1;
constexpr UINT_PTR kPointerTimer = 2;
void FireWatchdog(HWND surface); // 定义在 Impl 之后
void PollPointer(HWND surface);  // 定义在 Impl 之后
void ResizeSurface(WebWallpaper::Impl* impl); // 定义在 Impl 之后

LRESULT CALLBACK SurfaceProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_NCHITTEST) return HTTRANSPARENT; // 壁纸不吃鼠标
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_TIMER && wp == kWatchdogTimer) {
        FireWatchdog(hwnd);
        return 0;
    }
    if (message == WM_TIMER && wp == kPointerTimer) {
        PollPointer(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}
} // namespace

struct WebWallpaper::Impl {
    HWND surface{}, worker{};
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
    EventRegistrationToken messageToken{};
    ErrorHandler onError;
    MessageHandler onMessage;
    // 每次 Play/Stop 递增：回调带着自己那次的值回来，对不上就说明这次播放已经结束。
    unsigned generation{};
    bool shown{};
    bool paused{};
    bool pointerInside{};
    double lastU{-1}, lastV{-1};
    int lastButtons{-1};
};

namespace {
// 首帧看门狗：30 秒还没 ready 就当作这次渲染失败，让调用方回退到 Wallpaper Engine。
void FireWatchdog(HWND surface) {
    KillTimer(surface, kWatchdogTimer);
    auto* impl = reinterpret_cast<WebWallpaper::Impl*>(GetWindowLongPtrW(surface, GWLP_USERDATA));
    if (!impl || impl->shown || !impl->onError) return;
    impl->onError(L"首帧超时（30 秒）：这个场景可能不被支持，或资源太大");
}

// 指针是否真的落在桌面上（而不是某个窗口/图标之上）。
bool CursorOverDesktop(const POINT& point) {
    const HWND under = WindowFromPoint(point);
    if (!under) return false;
    wchar_t name[64]{};
    if (!GetClassNameW(under, name, 64)) return false;
    return wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0 ||
           wcscmp(name, L"SysListView32") == 0 || wcscmp(name, L"SHELLDLL_DefView") == 0;
}

// 壁纸层在图标下面，收不到鼠标，所以像 WE 那样自己轮询光标再推进去。
void PollPointer(HWND surface) {
    auto* impl = reinterpret_cast<WebWallpaper::Impl*>(GetWindowLongPtrW(surface, GWLP_USERDATA));
    if (!impl || !impl->webview || !impl->shown || impl->paused) return;

    POINT cursor{};
    if (!GetCursorPos(&cursor)) return;
    RECT rect{};
    if (!GetWindowRect(surface, &rect)) return;
    const double width = rect.right - rect.left;
    const double height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) return;

    const bool inside = cursor.x >= rect.left && cursor.x < rect.right && cursor.y >= rect.top &&
                        cursor.y < rect.bottom;
    if (!inside) {
        if (impl->pointerInside) {
            impl->pointerInside = false;
            impl->webview->PostWebMessageAsJson(L"{\"cmd\":\"leave\"}");
        }
        return;
    }

    const double u = std::clamp((cursor.x - rect.left) / width, 0.0, 1.0);
    const double v = std::clamp((cursor.y - rect.top) / height, 0.0, 1.0);
    // 只有真的点在桌面上才把左键传下去；点在图标或别的窗口上不算点壁纸。
    const int buttons = (CursorOverDesktop(cursor) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) ? 1 : 0;

    if (impl->pointerInside && buttons == impl->lastButtons && std::abs(u - impl->lastU) < 0.0015 &&
        std::abs(v - impl->lastV) < 0.0015) {
        return;
    }
    impl->pointerInside = true;
    impl->lastU = u;
    impl->lastV = v;
    impl->lastButtons = buttons;

    wchar_t json[160]{};
    swprintf_s(json, L"{\"cmd\":\"pointer\",\"u\":%.4f,\"v\":%.4f,\"buttons\":%d}", u, v, buttons);
    impl->webview->PostWebMessageAsJson(json);
}

// 供 WebView2 回调使用：回调里没有 WebWallpaper 实例，只有 Impl 的共享所有权。
void ResizeSurface(WebWallpaper::Impl* impl) {
    if (!impl || !impl->controller || !impl->surface) return;
    RECT client{};
    GetClientRect(impl->surface, &client);
    RECT bounds{0, 0, client.right, client.bottom};
    impl->controller->put_Bounds(bounds);
}
} // namespace

WebWallpaper::WebWallpaper() : impl_(std::make_shared<Impl>()) {}

WebWallpaper::~WebWallpaper() {
    Stop();
    // 不 delete：可能还有晚到的 WebView2 回调持有它，最后一份引用释放时才真正销毁。
    impl_.reset();
}

bool WebWallpaper::Active() const {
    return impl_ && impl_->controller;
}

bool WebWallpaper::Ready() const {
    return impl_ && impl_->shown;
}

void WebWallpaper::Reload() {
    if (impl_ && impl_->webview) {
        impl_->shown = false;
        if (impl_->surface) {
            ShowWindow(impl_->surface, SW_HIDE);
            SetTimer(impl_->surface, kWatchdogTimer, 30000, nullptr);
        }
        impl_->webview->Reload();
    }
}

void WebWallpaper::SetPaused(bool paused) {
    if (!impl_ || impl_->paused == paused) return;
    impl_->paused = paused;
    // 不可见 = Chromium 停止合成与 rAF，这是最省电的一档；再给页面发条消息，让它停掉自己的循环。
    if (impl_->controller) impl_->controller->put_IsVisible(paused ? FALSE : TRUE);
    if (impl_->webview)
        impl_->webview->PostWebMessageAsJson(paused ? L"{\"cmd\":\"pause\"}" : L"{\"cmd\":\"resume\"}");
}

void WebWallpaper::Resize() {
    ResizeSurface(impl_.get());
}

void WebWallpaper::Stop() {
    if (!impl_) return;
    // 先让飞行中的回调失效：它们醒来发现 generation 变了就直接返回。
    ++impl_->generation;
    impl_->onError = nullptr;
    impl_->onMessage = nullptr;
    if (impl_->webview && impl_->messageToken.value) {
        impl_->webview->remove_WebMessageReceived(impl_->messageToken);
        impl_->messageToken.value = 0;
    }
    if (impl_->controller) {
        impl_->controller->Close();
        impl_->controller.Reset();
    }
    impl_->webview.Reset();
    if (impl_->surface && IsWindow(impl_->surface)) {
        KillTimer(impl_->surface, kWatchdogTimer);
        KillTimer(impl_->surface, kPointerTimer);
        SetWindowLongPtrW(impl_->surface, GWLP_USERDATA, 0);
        DestroyWindow(impl_->surface);
    }
    impl_->surface = nullptr;
    impl_->worker = nullptr;
    impl_->shown = false;
}

bool WebWallpaper::Play(HINSTANCE instance, const std::wstring& workshopRoot, const std::wstring& projectId,
                        ErrorHandler onError, MessageHandler onMessage) {
    Stop();
    if (!impl_) return false;
    // 回调只持有 Impl 的共享所有权（不碰 WebWallpaper 实例）：WebView2 的环境创建是异步的，
    // 回调可能在 Stop() 之后、甚至 WebWallpaper 已经销毁之后才到，此时它只应安全地什么也不做。
    const std::shared_ptr<Impl> impl = impl_;
    impl->onError = std::move(onError);
    impl->onMessage = std::move(onMessage);
    const unsigned generation = ++impl->generation;

    // 1) 建一个挂在 WorkerW 下的子窗口，WebView2 就画在它上面。
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = SurfaceProc;
        wc.hInstance = instance;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc)) return false;
        registered = true;
    }

    const HWND worker = FindWallpaperWorker();
    if (!worker) return false;
    impl->worker = worker;

    const RECT screen = PrimaryBounds();
    impl->surface = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClassName, L"LiteWallpaper.Web",
                                    WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0,
                                    screen.right - screen.left, screen.bottom - screen.top, worker, nullptr,
                                    instance, nullptr);
    if (!impl->surface) {
        impl->worker = nullptr;
        return false;
    }

    RECT target = screen;
    MapWindowPoints(HWND_DESKTOP, worker, reinterpret_cast<POINT*>(&target), 2);
    SetWindowPos(impl->surface, HWND_BOTTOM, target.left, target.top, target.right - target.left,
                 target.bottom - target.top, SWP_NOACTIVATE);
    SetWindowLongPtrW(impl->surface, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(impl.get()));

    // 2) 起 WebView2：把 app.local 指到 exe\web，wallpaper.local 指到工坊目录。
    const std::wstring webRoot = WebRoot();
    const std::wstring url = std::wstring(L"https://") + kAppHost + L"/player.html?id=" + projectId;

    // 壁纸窗口永远被别的窗口盖着，Chromium 默认会把"被遮挡窗口"降频到几乎不渲染；
    // 关掉原生遮挡检测与后台节流，动画才会一直跑。
    Microsoft::WRL::ComPtr<CoreWebView2EnvironmentOptions> options =
        Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    options->put_AdditionalBrowserArguments(
        L"--disable-features=CalculateNativeWinOcclusion --disable-backgrounding-occluded-windows --disable-renderer-backgrounding");

    const HRESULT started = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, UserDataFolder().c_str(), options.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [impl, generation, workshopRoot, webRoot, url](HRESULT result,
                                                          ICoreWebView2Environment* environment) -> HRESULT {
                diag::SetStage(diag::WebCallback);
                // 回调里抛出的异常会穿过 COM 边界把整个进程带走，所以这里只做"报告 + 返回"。
                try {
                    if (generation != impl->generation) return S_OK; // 这次播放已经结束
                    if (FAILED(result) || !environment) {
                        if (impl->onError) impl->onError(L"WebView2 环境初始化失败（运行时是否已安装？）");
                        return S_OK;
                    }
                    environment->CreateCoreWebView2Controller(
                        impl->surface,
                        Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [impl, generation, environment, workshopRoot, webRoot, url](
                                HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
                                diag::SetStage(diag::WebCallback);
                                try {
                                    if (generation != impl->generation) return S_OK;
                                    if (FAILED(hr) || !controller) {
                                        if (impl->onError) impl->onError(L"WebView2 控制器创建失败");
                                        return S_OK;
                                    }
                                    impl->controller = controller;
                                    controller->put_IsVisible(TRUE);
                                    ResizeSurface(impl.get());

                                    ComPtr<ICoreWebView2> webview;
                                    controller->get_CoreWebView2(&webview);
                                    impl->webview = webview;

                                    ComPtr<ICoreWebView2_3> webview3;
                                    if (SUCCEEDED(webview.As(&webview3))) {
                                        webview3->SetVirtualHostNameToFolderMapping(
                                            kAppHost, webRoot.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                                        webview3->SetVirtualHostNameToFolderMapping(
                                            kWallpaperHost, workshopRoot.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                                    }

                                    webview->add_WebMessageReceived(
                                        Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                            [impl, generation](ICoreWebView2*,
                                                               ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                                try {
                                                    if (generation != impl->generation) return S_OK;
                                                    LPWSTR json{};
                                                    if (SUCCEEDED(args->get_WebMessageAsJson(&json)) && json) {
                                                        const std::wstring message(json);
                                                        CoTaskMemFree(json);
                                                        if (impl->onMessage) impl->onMessage(message);
                                                        if (message.find(L"\"ready\"") != std::wstring::npos &&
                                                            impl->surface) {
                                                            impl->shown = true;
                                                            KillTimer(impl->surface, kWatchdogTimer);
                                                            ShowWindow(impl->surface, SW_SHOWNOACTIVATE);
                                                            SetTimer(impl->surface, kPointerTimer, 33, nullptr);
                                                        } else if (message.find(L"\"error\"") != std::wstring::npos) {
                                                            if (impl->onError) impl->onError(L"页面报告渲染错误");
                                                        }
                                                    }
                                                } catch (...) {
                                                    diag::Mark(L"WARN", L"网页消息回调异常");
                                                }
                                                return S_OK;
                                            })
                                            .Get(),
                                        &impl->messageToken);

                                    webview->add_NavigationCompleted(
                                        Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                            [impl, generation](ICoreWebView2*,
                                                               ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                                                try {
                                                    if (generation != impl->generation) return S_OK;
                                                    BOOL ok = FALSE;
                                                    args->get_IsSuccess(&ok);
                                                    if (!ok) {
                                                        COREWEBVIEW2_WEB_ERROR_STATUS status{};
                                                        args->get_WebErrorStatus(&status);
                                                        if (impl->onError)
                                                            impl->onError(L"页面加载失败，错误码 " +
                                                                          std::to_wstring(static_cast<int>(status)));
                                                    }
                                                } catch (...) {
                                                    diag::Mark(L"WARN", L"导航完成回调异常");
                                                }
                                                return S_OK;
                                            })
                                            .Get(),
                                        nullptr);

                                    webview->Navigate(url.c_str());
                                    if (impl->surface) SetTimer(impl->surface, kWatchdogTimer, 30000, nullptr);
                                } catch (const std::exception& e) {
                                    diag::Mark(L"ERROR", L"WebView2 控制器回调异常: " + diag::FromUtf8(e.what()));
                                    if (generation == impl->generation && impl->onError)
                                        impl->onError(L"WebView2 初始化过程中出错");
                                } catch (...) {
                                    diag::Mark(L"ERROR", L"WebView2 控制器回调未知异常");
                                }
                                return S_OK;
                            })
                            .Get());
                } catch (const std::exception& e) {
                    diag::Mark(L"ERROR", L"WebView2 环境回调异常: " + diag::FromUtf8(e.what()));
                    if (generation == impl->generation && impl->onError) impl->onError(L"WebView2 环境初始化过程中出错");
                } catch (...) {
                    diag::Mark(L"ERROR", L"WebView2 环境回调未知异常");
                }
                return S_OK;
            })
            .Get());

    if (FAILED(started)) {
        Stop();
        return false;
    }
    return true;
}