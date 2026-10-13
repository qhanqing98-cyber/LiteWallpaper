#include "settings.h"
#include <filesystem>
#include <algorithm>

namespace {
constexpr COLORREF Background = RGB(246, 247, 243);
constexpr COLORREF Ink = RGB(33, 48, 43);
constexpr COLORREF Muted = RGB(82, 99, 91);
constexpr COLORREF Accent = RGB(22, 112, 83);
constexpr COLORREF Error = RGB(157, 48, 35);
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
    background_ = CreateSolidBrush(Background);
    fieldBrush_ = CreateSolidBrush(RGB(234, 239, 232));
    heading_ = Add(L"STATIC", L"让桌面动起来", SS_LEFT);
    subtitle_ = Add(L"STATIC", L"轻量动态壁纸  /  主显示器", SS_LEFT);
    status_ = Add(L"STATIC", L"选择你的第一段视频", SS_LEFT);
    detail_ = Add(L"STATIC", L"选择本地 H.264 MP4，作为静音循环的桌面背景。", SS_LEFT);
    fileLabel_ = Add(L"STATIC", L"当前视频", SS_LEFT);
    filename_ = Add(L"STATIC", L"尚未选择", SS_LEFT | SS_PATHELLIPSIS);
    path_ = Add(L"EDIT", L"选择视频后，文件路径会显示在这里。",
        ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 120);
    choose_ = Add(L"BUTTON", L"选择视频(&O)…", BS_DEFPUSHBUTTON | WS_TABSTOP, ID_CHOOSE);
    pause_ = Add(L"BUTTON", L"暂停播放(&P)", BS_PUSHBUTTON | WS_TABSTOP, ID_PAUSE);
    reload_ = Add(L"BUTTON", L"重新加载(&R)", BS_PUSHBUTTON | WS_TABSTOP, ID_RELOAD);
    covered_ = Add(L"BUTTON", L"全屏／最大化时自动暂停(&A)", BS_AUTOCHECKBOX | BS_MULTILINE | WS_TABSTOP, ID_PAUSE_COVERED);
    behavior_ = Add(L"STATIC", L"锁屏、息屏和睡眠时暂停；使用电池时继续播放。\r\n静音循环 · 等比例铺满 · 居中裁剪", SS_LEFT);
    error_ = Add(L"STATIC", L"", SS_LEFT);
    hide_ = Add(L"BUTTON", L"返回托盘(&B)", BS_PUSHBUTTON | WS_TABSTOP, ID_HIDE_SETTINGS);
    exit_ = Add(L"BUTTON", L"退出程序(&X)", BS_PUSHBUTTON | WS_TABSTOP, ID_EXIT);
    Fonts();
    Layout();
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
    for (HWND control : {subtitle_, detail_, fileLabel_, filename_, path_, choose_, pause_, reload_,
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
    place(status_, 0, 123, width, 30);
    place(detail_, 0, 162, width, 44);
    place(fileLabel_, 0, 222, width, 22);
    place(filename_, 0, 249, width, 27);
    place(path_, 0, 282, width, 50);
    place(choose_, 0, 347, px(144), 42);
    place(pause_, 156, 347, px(130), 42);
    place(reload_, 298, 347, px(130), 42);
    place(covered_, 0, 416, width, 34);
    place(behavior_, 0, 458, width, 48);
    place(error_, 0, 518, width, 44);
    const int footer = std::max(px(580), static_cast<int>(r.bottom) - px(70));
    MoveWindow(hide_, margin, footer, px(144), px(40), TRUE);
    MoveWindow(exit_, r.right - margin - px(130), footer, px(130), px(40), TRUE);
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
    if (m.state.failed) { status = L"这段视频暂时无法播放"; detail = L"可以重新加载，或选择另一段 H.264 MP4 视频。"; }
    else if (m.video.empty()) { status = L"选择你的第一段视频"; detail = L"选择本地 H.264 MP4，作为静音循环的桌面背景。"; }
    else if (!m.state.loaded) { status = L"正在加载视频…"; detail = L"正在准备播放资源，完成后会自动应用到桌面。"; }
    else if (m.state.manualPause) { status = L"已手动暂停"; detail = L"点击“继续播放”恢复；系统状态变化不会取消你的暂停。"; }
    else if (m.active) { status = L"正在播放"; detail = L"视频已应用到主屏幕，正在静音循环。"; }
    else if (m.state.locked) { status = L"已自动暂停 · 屏幕锁定"; detail = L"解锁并显示桌面后会自动恢复。"; }
    else if (m.state.displayOff || m.state.suspended) { status = L"已自动暂停 · 屏幕休眠"; detail = L"屏幕唤醒并显示桌面后会自动恢复。"; }
    else if (m.state.covered) { status = L"已自动暂停 · 桌面被遮挡"; detail = L"离开全屏或最大化窗口后会恢复，也可以关闭下方开关。"; }
    else { status = L"正在恢复桌面"; detail = L"等待桌面窗口就绪；若未恢复，请尝试重新加载。"; }
    SetText(status_, status);
    SetText(detail_, detail);
    SetText(filename_, m.video.empty() ? L"尚未选择" : std::filesystem::path(m.video).filename().wstring());
    SetText(path_, m.video.empty() ? L"选择视频后，文件路径会显示在这里。" : m.video);
    SetText(pause_, m.state.manualPause ? L"继续播放(&P)" : L"暂停播放(&P)");
    EnableWindow(pause_, m.state.loaded && !m.state.failed);
    EnableWindow(reload_, !m.video.empty());
    SendMessageW(covered_, BM_SETCHECK, m.pauseCovered ? BST_CHECKED : BST_UNCHECKED, 0);
    SetText(error_, m.error.substr(0, m.error.find(L'\n')));
}
void SettingsView::FocusPrimary() const { if (choose_) SetFocus(choose_); }
bool SettingsView::HandleMessage(UINT message, WPARAM wp, LPARAM lp, LRESULT& result) {
    if (!parent_) return false;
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
        RECT minimum{0, 0, MulDiv(620, dpi_, 96), MulDiv(650, dpi_, 96)};
        AdjustWindowRectExForDpi(&minimum, static_cast<DWORD>(GetWindowLongPtrW(parent_, GWL_STYLE)), FALSE, 0, dpi_);
        limits->ptMinTrackSize = POINT{minimum.right - minimum.left, minimum.bottom - minimum.top};
        result = 0;
        return true;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT || message == WM_CTLCOLORBTN) {
        HDC dc = reinterpret_cast<HDC>(wp);
        HWND control = reinterpret_cast<HWND>(lp);
        SetTextColor(dc, control == error_ ? Error : control == status_ ? Accent :
            (control == subtitle_ || control == behavior_ || control == fileLabel_) ? Muted : Ink);
        SetBkColor(dc, control == path_ ? RGB(234, 239, 232) : Background);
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
