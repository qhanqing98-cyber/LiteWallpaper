#include "settings.h"
#include <dwmapi.h>
#include <uxtheme.h>
#include <commctrl.h>
#include <filesystem>
#include <algorithm>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {
// 浅色主题：延续薄荷绿品牌色，中性色偏暖，避免纯灰。
struct Theme { COLORREF background, field, ink, muted, accent, error, amber; };
constexpr Theme LightPalette{RGB(246, 247, 243), RGB(234, 239, 232), RGB(33, 48, 43), RGB(82, 99, 91),
                              RGB(22, 112, 83), RGB(157, 48, 35), RGB(176, 122, 20)};
// 深色主题：底色带绿调的近黑（不用纯黑），强调色提亮保证对比度。
constexpr Theme DarkPalette{RGB(17, 19, 18), RGB(30, 33, 31), RGB(228, 233, 229), RGB(139, 149, 142),
                            RGB(94, 201, 158), RGB(235, 108, 90), RGB(219, 167, 86)};

// uxtheme 未公开的深色模式入口，按序号解析；1809 之前不存在，全部判空降级。
struct UxTheme {
    bool (WINAPI* allowDark)(HWND, bool){};
    int (WINAPI* preferredAppMode)(int){};
    UxTheme() {
        HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (ux) {
            allowDark = reinterpret_cast<bool (WINAPI*)(HWND, bool)>(GetProcAddress(ux, MAKEINTRESOURCEA(133)));
            preferredAppMode = reinterpret_cast<int (WINAPI*)(int)>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
        }
    }
};
UxTheme& Ux() { static UxTheme ux; return ux; }
}
bool SystemUsesLightTheme() {
    DWORD value = 1, size = sizeof(value), type = 0;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                             reinterpret_cast<BYTE*>(&value), &size) != ERROR_SUCCESS) value = 1;
        RegCloseKey(key);
    }
    return value != 0;
}
SettingsView::~SettingsView() {
    for (auto font : {bodyFont_, titleFont_, statusFont_}) if (font) DeleteObject(font);
    if (background_) DeleteObject(background_);
    if (fieldBrush_) DeleteObject(fieldBrush_);
}
HWND SettingsView::Add(const wchar_t* type, const wchar_t* text, DWORD style, UINT id) {
    HWND control = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, parent_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
        reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent_, GWLP_HINSTANCE)), nullptr);
    if (!control) throw HrError(HRESULT_FROM_WIN32(GetLastError()), "Create settings control");
    return control;
}
void SettingsView::Create(HWND parent) {
    parent_ = parent;
    static bool appModeChosen = false; // 进程内只需要声明一次“允许深色样式”。
    if (!appModeChosen && Ux().preferredAppMode) Ux().preferredAppMode(1);
    appModeChosen = true;
    heading_ = Add(L"STATIC", L"让桌面动起来", SS_LEFT);
    subtitle_ = Add(L"STATIC", L"轻量动态壁纸  /  主显示器", SS_LEFT);
    status_ = Add(L"STATIC", L"选择你的第一段视频", SS_LEFT);
    dot_ = Add(L"STATIC", L"", SS_OWNERDRAW); // 状态点：颜色随状态与主题变化
    detail_ = Add(L"STATIC", L"选择本地 H.264 MP4，作为静音循环的桌面背景。", SS_LEFT);
    fileLabel_ = Add(L"STATIC", L"当前视频", SS_LEFT);
    filename_ = Add(L"STATIC", L"尚未选择", SS_LEFT | SS_PATHELLIPSIS);
    path_ = Add(L"EDIT", L"选择视频后，文件路径会显示在这里。",
        ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 120);
    choose_ = Add(L"BUTTON", L"选择视频(&O)…", BS_DEFPUSHBUTTON | WS_TABSTOP, ID_CHOOSE);
    library_ = Add(L"BUTTON", L"壁纸引擎库(&L)…", BS_PUSHBUTTON | WS_TABSTOP, ID_CHOOSE_LIBRARY);
    pause_ = Add(L"BUTTON", L"暂停播放(&P)", BS_PUSHBUTTON | WS_TABSTOP, ID_PAUSE);
    reload_ = Add(L"BUTTON", L"重新加载(&R)", BS_PUSHBUTTON | WS_TABSTOP, ID_RELOAD);
    progress_ = Add(L"msctls_progress32", L"", PBS_MARQUEE); // 加载中的流动进度条
    SendMessageW(progress_, PBM_SETMARQUEE, TRUE, 40);
    covered_ = Add(L"BUTTON", L"全屏／最大化时自动暂停(&A)", BS_AUTOCHECKBOX | BS_MULTILINE | WS_TABSTOP, ID_PAUSE_COVERED);
    behavior_ = Add(L"STATIC", L"锁屏、息屏和睡眠时暂停；使用电池时继续播放。\r\n静音循环 · 等比例铺满 · 居中裁剪", SS_LEFT);
    error_ = Add(L"STATIC", L"", SS_LEFT);
    hide_ = Add(L"BUTTON", L"返回托盘(&B)", BS_PUSHBUTTON | WS_TABSTOP, ID_HIDE_SETTINGS);
    // 退出是破坏性操作：自绘扁平文字按钮，视觉权重低于普通操作。
    exit_ = Add(L"BUTTON", L"退出程序(&X)", BS_OWNERDRAW | WS_TABSTOP, ID_EXIT);
    Fonts();
    Layout();
    ApplyTheme(!SystemUsesLightTheme());
}
void SettingsView::Fonts() {
    dpi_ = GetDpiForWindow(parent_);
    if (!dpi_) dpi_ = 96;
    HFONT body = CreateFontW(-MulDiv(10, dpi_, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT title = CreateFontW(-MulDiv(23, dpi_, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT status = CreateFontW(-MulDiv(14, dpi_, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    for (HWND control : {subtitle_, detail_, fileLabel_, filename_, path_, choose_, library_, pause_, reload_,
                         covered_, behavior_, error_, hide_, exit_}) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(body), TRUE);
    SendMessageW(heading_, WM_SETFONT, reinterpret_cast<WPARAM>(title), TRUE);
    SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(status), TRUE);
    for (auto font : {bodyFont_, titleFont_, statusFont_}) if (font) DeleteObject(font);
    bodyFont_ = body;
    titleFont_ = title;
    statusFont_ = status;
}
void SettingsView::Layout() {
    if (!parent_) return;
    RECT r{};
    GetClientRect(parent_, &r);
    const auto px = [this](int n) { return MulDiv(n, dpi_, 96); };
    const int margin = px(32), width = std::max(px(520), static_cast<int>(r.right) - margin * 2);
    auto place = [&](HWND child, int x, int y, int w, int h) { MoveWindow(child, margin + px(x), px(y), w, px(h), TRUE); };
    place(heading_, 0, 26, width, 44);
    place(subtitle_, 0, 76, width, 24);
    place(dot_, 0, 131, px(14), 14); // 宽度也是像素值，必须一起缩放（INVARIANTS C7）
    place(status_, 20, 123, width - px(20), 30);
    place(detail_, 0, 162, width, 44);
    place(progress_, 0, 210, width, 6);
    place(fileLabel_, 0, 222, width, 22);
    place(filename_, 0, 249, width, 27);
    place(path_, 0, 282, width, 50);
    // 第一行动作：本地视频 / 壁纸引擎库，两个入口等宽并列。
    // 注意：half / width 已经是像素值，这里直接给像素坐标，不能再走会按 DPI 缩放的 place()。
    const int actionGap = px(8);
    const int half = (width - actionGap) / 2;
    place(choose_, 0, 347, half, 42);
    MoveWindow(library_, margin + half + actionGap, px(347), width - half - actionGap, px(42), TRUE);
    // 第二行只在选中视频后出现，但位置固定，避免布局跳动。
    place(pause_, 0, 399, px(144), 42);
    place(reload_, 156, 399, px(144), 42);
    place(covered_, 0, 458, width, 34);
    place(behavior_, 0, 500, width, 48);
    place(error_, 0, 560, width, 44);
    const int footer = std::max(px(622), static_cast<int>(r.bottom) - px(70));
    MoveWindow(exit_, margin, footer + px(4), px(120), px(32), TRUE);
    MoveWindow(hide_, r.right - margin - px(144), footer, px(144), px(40), TRUE);
}
void SettingsView::SetText(HWND control, const std::wstring& text) {
    if (!control) return;
    const int length = GetWindowTextLengthW(control);
    std::wstring previous(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(control, previous.data(), length + 1);
    previous.resize(length);
    if (previous != text) SetWindowTextW(control, text.c_str());
}
void SettingsView::Update(const SettingsModel& m) {
    if (!parent_) return;
    std::wstring status, detail;
    if (m.web) {
        if (m.state.failed) { status = L"这个场景没能渲染"; detail = L"可以重新加载，或换一张；复杂场景也可交给 Wallpaper Engine。"; }
        else if (!m.state.loaded) { status = L"正在打开壁纸…"; detail = L"正在定位创意工坊目录，稍后自动应用。"; }
        else if (m.state.manualPause) { status = L"已手动暂停"; detail = L"点击“继续播放”恢复；系统状态变化不会取消你的暂停。"; }
        else if (m.active) { status = L"正在渲染"; detail = L"场景壁纸已应用到主屏幕，由内置 WebGL 引擎实时绘制。"; }
        else if (!m.state.attached) { status = L"正在准备场景…"; detail = L"首次加载较大的场景需要几秒，完成后自动显示。"; }
        else if (m.state.locked) { status = L"已自动暂停 · 屏幕锁定"; detail = L"解锁并显示桌面后会自动恢复渲染。"; }
        else if (m.state.displayOff || m.state.suspended) { status = L"已自动暂停 · 屏幕休眠"; detail = L"屏幕唤醒并显示桌面后会自动恢复渲染。"; }
        else if (m.state.covered && m.pauseCovered) { status = L"已自动暂停 · 桌面被遮挡"; detail = L"离开全屏或最大化窗口后恢复，也可以关闭下方开关。"; }
        else { status = L"正在恢复场景"; detail = L"等待壁纸窗口就绪；若未恢复，请尝试重新加载。"; }
        SetText(status_, status);
        SetText(detail_, detail);
        SetText(fileLabel_, L"当前壁纸");
        SetText(filename_, m.video);
        SetText(path_, L"由内置 WebGL 引擎渲染，不需要 Wallpaper Engine。");
        SetText(pause_, m.state.manualPause ? L"继续播放(&P)" : L"暂停播放(&P)");
        ShowWindow(progress_, m.state.loaded && !m.state.attached && !m.state.failed ? SW_SHOW : SW_HIDE);
        ShowWindow(pause_, SW_SHOW);
        ShowWindow(reload_, SW_SHOW);
        if (emptyState_) { emptyState_ = false; Layout(); }
        EnableWindow(pause_, m.state.loaded && !m.state.failed);
        EnableWindow(reload_, true);
        SendMessageW(covered_, BM_SETCHECK, m.pauseCovered ? BST_CHECKED : BST_UNCHECKED, 0);
        SetText(error_, L"");
        if (m.state.failed) dotState_ = DotState::Failed;
        else if (m.active) dotState_ = DotState::Playing;
        else dotState_ = DotState::Paused;
        InvalidateRect(dot_, nullptr, FALSE);
        return;
    }
    SetText(fileLabel_, L"当前视频");
    if (m.state.failed) { status = L"这段视频暂时无法播放"; detail = L"可以重新加载，或选择另一段 H.264 MP4 视频。"; }
    else if (m.video.empty()) { status = L"选择你的第一段视频"; detail = L"选择本地 H.264 MP4，作为静音循环的桌面背景。"; }
    else if (!m.state.loaded) { status = L"正在加载视频…"; detail = L"正在准备播放资源，完成后会自动应用到桌面。"; }
    else if (m.state.manualPause) { status = L"已手动暂停"; detail = L"点击“继续播放”恢复；系统状态变化不会取消你的暂停。"; }
    else if (m.active) { status = L"正在播放"; detail = L"视频已应用到主屏幕，正在静音循环。"; }
    else if (m.state.locked) { status = L"已自动暂停 · 屏幕锁定"; detail = L"解锁并显示桌面后会自动恢复。"; }
    else if (m.state.displayOff || m.state.suspended) { status = L"已自动暂停 · 屏幕休眠"; detail = L"屏幕唤醒并显示桌面后会自动恢复。"; }
    else if (m.state.covered && m.pauseCovered) { status = L"已自动暂停 · 桌面被遮挡"; detail = L"离开全屏或最大化窗口后会恢复，也可以关闭下方开关。"; }
    else { status = L"正在恢复桌面"; detail = L"等待桌面窗口就绪；若未恢复，请尝试重新加载。"; }
    SetText(status_, status);
    SetText(detail_, detail);
    SetText(filename_, m.video.empty() ? L"尚未选择" : std::filesystem::path(m.video).filename().wstring());
    SetText(path_, m.video.empty() ? L"选择视频后，文件路径会显示在这里。" : m.video);
    SetText(pause_, m.state.manualPause ? L"继续播放(&P)" : L"暂停播放(&P)");
    const bool empty = m.video.empty();
    const bool loading = !empty && !m.state.loaded && !m.state.failed;
    ShowWindow(progress_, loading ? SW_SHOW : SW_HIDE);
    ShowWindow(pause_, empty ? SW_HIDE : SW_SHOW);
    ShowWindow(reload_, empty ? SW_HIDE : SW_SHOW);
    if (empty != emptyState_) { emptyState_ = empty; Layout(); }
    EnableWindow(pause_, m.state.loaded && !m.state.failed);
    EnableWindow(reload_, !empty);
    SendMessageW(covered_, BM_SETCHECK, m.pauseCovered ? BST_CHECKED : BST_UNCHECKED, 0);
    SetText(error_, m.error.substr(0, m.error.find(L'\n')));
    if (m.state.failed) dotState_ = DotState::Failed;
    else if (m.active) dotState_ = DotState::Playing;
    else if (m.state.loaded) dotState_ = DotState::Paused;
    else dotState_ = DotState::Idle;
    InvalidateRect(dot_, nullptr, FALSE);
}
void SettingsView::FocusPrimary() const { if (choose_) SetFocus(choose_); }
void SettingsView::ApplyTheme(bool dark) {
    const Theme t = dark ? DarkPalette : LightPalette;
    palette_ = {t.background, t.field, t.ink, t.muted, t.accent, t.error, t.amber};
    if (background_) DeleteObject(background_);
    if (fieldBrush_) DeleteObject(fieldBrush_);
    background_ = CreateSolidBrush(palette_.background);
    fieldBrush_ = CreateSolidBrush(palette_.field);
    if (!parent_) return;
    // 标题栏跟随主题：DWMWA_USE_IMMERSIVE_DARK_MODE=20（1903 前=19）。
    BOOL frame = dark;
    if (FAILED(DwmSetWindowAttribute(parent_, 20, &frame, sizeof(frame))))
        DwmSetWindowAttribute(parent_, 19, &frame, sizeof(frame));
    if (Ux().allowDark) {
        for (HWND control : {choose_, library_, pause_, reload_, covered_, hide_, progress_}) {
            SetWindowTheme(control, dark ? L"Explorer" : nullptr, nullptr);
            Ux().allowDark(control, dark);
            SendMessageW(control, WM_THEMECHANGED, 0, 0);
        }
        SetWindowTheme(path_, dark ? L"CFD" : nullptr, nullptr);
        Ux().allowDark(path_, dark);
        SendMessageW(path_, WM_THEMECHANGED, 0, 0);
    }
    if (progress_) { // 进度条手动配色，不依赖主题是否生效
        SendMessageW(progress_, PBM_SETBKCOLOR, 0, static_cast<LPARAM>(palette_.field));
        SendMessageW(progress_, PBM_SETBARCOLOR, 0, static_cast<LPARAM>(palette_.accent));
    }
    InvalidateRect(parent_, nullptr, TRUE);
}
void SettingsView::PaintDot(const DRAWITEMSTRUCT& item) const {
    const COLORREF color = dotState_ == DotState::Failed ? palette_.error :
        dotState_ == DotState::Playing ? palette_.accent :
        dotState_ == DotState::Paused ? palette_.amber : palette_.muted;
    const int width = item.rcItem.right - item.rcItem.left;
    const int height = item.rcItem.bottom - item.rcItem.top;
    const int side = std::max(0, std::min(width, height) - 2);
    if (!side) return;
    const int x = item.rcItem.left + (width - side) / 2;
    const int y = item.rcItem.top + (height - side) / 2;
    HBRUSH brush = CreateSolidBrush(color);
    HGDIOBJ oldBrush = SelectObject(item.hDC, brush);
    HGDIOBJ oldPen = SelectObject(item.hDC, GetStockObject(NULL_PEN));
    Ellipse(item.hDC, x, y, x + side, y + side);
    SelectObject(item.hDC, oldPen);
    SelectObject(item.hDC, oldBrush);
    DeleteObject(brush);
}
void SettingsView::PaintTextButton(const DRAWITEMSTRUCT& item) const {
    FillRect(item.hDC, &item.rcItem, background_);
    const int length = GetWindowTextLengthW(item.hwndItem);
    std::wstring label(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(item.hwndItem, label.data(), length + 1);
    label.resize(length);
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    SetTextColor(item.hDC, pressed ? palette_.ink : palette_.muted);
    SetBkMode(item.hDC, TRANSPARENT);
    RECT text = item.rcItem;
    if (pressed) { text.left += 1; text.top += 1; }
    HGDIOBJ oldFont = SelectObject(item.hDC, bodyFont_);
    DrawTextW(item.hDC, label.c_str(), -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(item.hDC, oldFont);
    if (item.itemState & ODS_FOCUS) DrawFocusRect(item.hDC, &item.rcItem);
}
bool SettingsView::HandleMessage(UINT message, WPARAM wp, LPARAM lp, LRESULT& result) {
    if (!parent_) return false;
    if (message == WM_DRAWITEM) {
        const auto item = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        if (item && item->hwndItem == dot_) { PaintDot(*item); result = TRUE; return true; }
        if (item && item->hwndItem == exit_) { PaintTextButton(*item); result = TRUE; return true; }
        return false;
    }
    if (message == WM_SIZE) { Layout(); result = 0; return true; }
    if (message == WM_DPICHANGED) {
        Fonts();
        auto rect = reinterpret_cast<RECT*>(lp);
        SetWindowPos(parent_, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        result = 0;
        return true;
    }
    if (message == WM_GETMINMAXINFO) {
        auto limits = reinterpret_cast<MINMAXINFO*>(lp);
        RECT minimum{0, 0, MulDiv(620, dpi_, 96), MulDiv(700, dpi_, 96)};
        AdjustWindowRectExForDpi(&minimum, static_cast<DWORD>(GetWindowLongPtrW(parent_, GWL_STYLE)), FALSE, 0, dpi_);
        limits->ptMinTrackSize = POINT{minimum.right - minimum.left, minimum.bottom - minimum.top};
        result = 0;
        return true;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT || message == WM_CTLCOLORBTN) {
        HDC dc = reinterpret_cast<HDC>(wp);
        HWND control = reinterpret_cast<HWND>(lp);
        SetTextColor(dc, control == error_ ? palette_.error : control == status_ ? palette_.accent :
            (control == subtitle_ || control == behavior_ || control == fileLabel_) ? palette_.muted : palette_.ink);
        SetBkColor(dc, control == path_ ? palette_.field : palette_.background);
        SetBkMode(dc, TRANSPARENT); // 主题按钮四周不留白边
        result = reinterpret_cast<LRESULT>(control == path_ ? fieldBrush_ : background_);
        return true;
    }
    if (message == WM_ERASEBKGND) { result = 1; return true; }
    if (message == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(parent_, &ps);
        FillRect(dc, &ps.rcPaint, background_);
        EndPaint(parent_, &ps);
        result = 0;
        return true;
    }
    return false;
}
