#include "desktop.h"
#include <dwmapi.h>
#include <cwchar>

namespace {
LRESULT CALLBACK WallpaperProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_CLOSE) { ShowWindow(hwnd, SW_HIDE); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
struct WorkerSearch { HWND worker{}; DWORD explorer{}; };
BOOL CALLBACK FindWorker(HWND top, LPARAM data) {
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
}
RECT PrimaryBounds() {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    return info.rcMonitor;
}
bool DesktopHost::Healthy() const {
    return IsWindow(window_) && (preview_ || (IsWindow(worker_) && GetParent(window_) == worker_));
}
bool DesktopHost::CreatePreview(HINSTANCE instance) {
    Destroy();
    preview_ = true;
    WNDCLASSW wc{};
    wc.lpfnWndProc = WallpaperProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"LiteWallpaper.Surface";
    RegisterClassW(&wc);
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName,
        L"LiteWallpaper Preview", WS_OVERLAPPEDWINDOW, 80, 80, 960, 540,
        nullptr, nullptr, instance, nullptr);
    return window_ != nullptr;
}
bool DesktopHost::AttachToDesktop(HINSTANCE instance) {
    if (Healthy()) { Resize(); return true; }
    Destroy();
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return false;
    // Explorer 的内部消息，要求生成图标后面的 WorkerW。必须使用超时调用。
    WorkerSearch search;
    GetWindowThreadProcessId(progman, &search.explorer);
    EnumWindows(FindWorker, reinterpret_cast<LPARAM>(&search));
    if (!search.worker) {
        // 只有找不到现成的 WorkerW 才触发 Explorer 创建；每次调用都发会不断新增窗口。
        static bool triggered = false;
        if (!triggered) {
            DWORD_PTR ignored{};
            SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_ABORTIFHUNG, 1000, &ignored);
            triggered = true;
        }
        search.worker = nullptr;
        GetWindowThreadProcessId(progman, &search.explorer);
        EnumWindows(FindWorker, reinterpret_cast<LPARAM>(&search));
    }
    if (!search.worker) return false;
    worker_ = search.worker;
    WNDCLASSW wc{};
    wc.lpfnWndProc = WallpaperProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"LiteWallpaper.Surface";
    RegisterClassW(&wc);
    // 直接创建子窗口，避免跨进程 SetParent 引起的 DPI 上下文重置。
    const auto oldDpi = SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(worker_));
    window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"LiteWallpaper",
        WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0, 1, 1, worker_, nullptr, instance, nullptr);
    if (oldDpi) SetThreadDpiAwarenessContext(oldDpi);
    if (!window_) { worker_ = nullptr; return false; }
    Resize();
    return true;
}
void DesktopHost::Resize() {
    if (!Healthy() || preview_) return;
    const auto oldDpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    RECT r = PrimaryBounds();
    MapWindowPoints(HWND_DESKTOP, worker_, reinterpret_cast<POINT*>(&r), 2);
    SetWindowPos(window_, HWND_BOTTOM, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOACTIVATE);
    if (oldDpi) SetThreadDpiAwarenessContext(oldDpi);
}
void DesktopHost::Show(bool visible) {
    if (IsWindow(window_)) {
        ShowWindow(window_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (visible && !IsWindowVisible(window_)) ShowWindow(window_, SW_SHOWNOACTIVATE);
    }
}
void DesktopHost::Destroy() {
    if (IsWindow(window_)) DestroyWindow(window_);
    window_ = worker_ = nullptr;
    preview_ = false;
}
bool PrimaryCovered(HWND wallpaper, HWND controller) {
    HWND top = GetForegroundWindow();
    if (!top || top == wallpaper || top == controller || IsIconic(top) || !IsWindowVisible(top)) return false;
    wchar_t name[128]{};
    GetClassNameW(top, name, 128);
    if (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW") ||
        !wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd")) return false;
    DWORD cloaked{};
    if (SUCCEEDED(DwmGetWindowAttribute(top, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    const auto style = GetWindowLongPtrW(top, GWL_EXSTYLE);
    if (style & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) return false;
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    const int regionType = GetWindowRgn(top, region);
    DeleteObject(region);
    if (regionType == COMPLEXREGION) return false;
    RECT window{};
    if (FAILED(DwmGetWindowAttribute(top, DWMWA_EXTENDED_FRAME_BOUNDS, &window, sizeof(window))))
        GetWindowRect(top, &window);
    RECT target = PrimaryBounds();
    if (IsZoomed(top)) {
        MONITORINFO mi{sizeof(mi)};
        HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        if (MonitorFromWindow(top, MONITOR_DEFAULTTONEAREST) != primary) return false;
        GetMonitorInfoW(primary, &mi);
        target = mi.rcWork; // 最大化窗口覆盖工作区；任务栏不算壁纸可见区域。
    }
    constexpr LONG tolerance = 2;
    return window.left <= target.left + tolerance && window.top <= target.top + tolerance &&
           window.right >= target.right - tolerance && window.bottom >= target.bottom - tolerance;
}