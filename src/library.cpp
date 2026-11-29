#include "library.h"
#include "settings.h"
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <cwchar>

// NOMINMAX 下 gdiplus 头需要 min/max
namespace Gdiplus {
using std::min;
using std::max;
}
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")

namespace {
constexpr const wchar_t* kClassName = L"LiteWallpaper.Library";
constexpr int kIdList = 2001;

struct Palette {
    COLORREF background, field, ink, muted, accent;
};
constexpr Palette kLight{RGB(246, 247, 243), RGB(234, 239, 232), RGB(33, 48, 43), RGB(82, 99, 91), RGB(22, 112, 83)};
constexpr Palette kDark{RGB(17, 19, 18), RGB(30, 33, 31), RGB(228, 233, 229), RGB(139, 149, 142), RGB(94, 201, 158)};

struct Dialog {
    HWND hwnd{}, list_{}, open_{}, cancel_{}, hint_{}, empty_{};
    const std::vector<WorkshopItem>* items{};
    std::vector<HBITMAP> thumbs;
    std::vector<bool> attempted;
    UINT dpi{96};
    int itemHeight{};
    int thumbWidth{}, thumbHeight{};
    HFONT bodyFont{}, smallFont{}, titleFont{};
    HBRUSH background{}, field{};
    Palette palette{};
    bool done{}, accepted{};
    WorkshopItem selected;
};

int Px(UINT dpi, int value) { return MulDiv(value, static_cast<int>(dpi), 96); }

HBITMAP LoadThumbnail(const std::wstring& path, int width, int height, COLORREF background) {
    if (path.empty() || width <= 0 || height <= 0) return nullptr;
    Gdiplus::Bitmap image(path.c_str());
    if (image.GetLastStatus() != Gdiplus::Ok || image.GetWidth() == 0 || image.GetHeight() == 0) return nullptr;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits{};
    HDC screen = GetDC(nullptr);
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC memory = bitmap ? CreateCompatibleDC(screen) : nullptr;
    if (bitmap && memory) {
        HGDIOBJ previous = SelectObject(memory, bitmap);
        {
            Gdiplus::Graphics graphics(memory);
            graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            graphics.Clear(Gdiplus::Color(255, GetRValue(background), GetGValue(background), GetBValue(background)));
            // 等比铺满后居中裁剪，避免预览图被拉伸变形。
            const Gdiplus::REAL sourceWidth = static_cast<Gdiplus::REAL>(image.GetWidth());
            const Gdiplus::REAL sourceHeight = static_cast<Gdiplus::REAL>(image.GetHeight());
            const Gdiplus::REAL scale = std::max(width / sourceWidth, height / sourceHeight);
            const Gdiplus::REAL cropWidth = width / scale;
            const Gdiplus::REAL cropHeight = height / scale;
            const Gdiplus::REAL offsetX = (sourceWidth - cropWidth) / 2.0f;
            const Gdiplus::REAL offsetY = (sourceHeight - cropHeight) / 2.0f;
            graphics.DrawImage(&image, Gdiplus::RectF(0.0f, 0.0f, static_cast<Gdiplus::REAL>(width),
                                                      static_cast<Gdiplus::REAL>(height)),
                               offsetX, offsetY, cropWidth, cropHeight, Gdiplus::UnitPixel);
        }
        SelectObject(memory, previous);
    }
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return bitmap;
}

void FillSolid(HDC dc, const RECT& rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void Print(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT rect) {
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ previous = SelectObject(dc, font);
    DrawTextW(dc, text.c_str(), -1, &rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, previous);
}

void PaintItem(Dialog& d, const DRAWITEMSTRUCT& item) {
    if (item.itemID == static_cast<UINT>(-1)) return;
    const size_t index = item.itemID;
    if (!d.items || index >= d.items->size()) return;

    const WorkshopItem& entry = (*d.items)[index];
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    FillSolid(item.hDC, item.rcItem, selected ? d.palette.field : d.palette.background);

    if (d.thumbs[index] == nullptr && !d.attempted[index]) {
        d.attempted[index] = true;
        d.thumbs[index] = LoadThumbnail(entry.preview, d.thumbWidth, d.thumbHeight, d.palette.field);
    }

    const int margin = Px(d.dpi, 10);
    RECT thumb{item.rcItem.left + margin, item.rcItem.top + margin, 0, 0};
    thumb.right = thumb.left + d.thumbWidth;
    thumb.bottom = thumb.top + d.thumbHeight;
    if (HBITMAP bitmap = d.thumbs[index]) {
        HDC memory = CreateCompatibleDC(item.hDC);
        if (memory) {
            HGDIOBJ previous = SelectObject(memory, bitmap);
            BitBlt(item.hDC, thumb.left, thumb.top, d.thumbWidth, d.thumbHeight, memory, 0, 0, SRCCOPY);
            SelectObject(memory, previous);
            DeleteDC(memory);
        }
    } else {
        FillSolid(item.hDC, thumb, d.palette.field);
        RECT hint = thumb;
        Print(item.hDC, d.smallFont, d.palette.muted, L"无预览", hint);
    }

    if (selected) FillSolid(item.hDC, RECT{item.rcItem.left, item.rcItem.top, item.rcItem.left + Px(d.dpi, 3), item.rcItem.bottom},
                            d.palette.accent);

    RECT text{thumb.right + margin, item.rcItem.top + Px(d.dpi, 6), item.rcItem.right - margin, item.rcItem.bottom - Px(d.dpi, 6)};
    RECT title = text;
    title.bottom = title.top + d.thumbHeight / 2;
    RECT detail = text;
    detail.top = title.bottom;
    Print(item.hDC, d.bodyFont, d.palette.ink, entry.title, title);
    Print(item.hDC, d.smallFont, d.palette.muted, entry.detail, detail);

    if (item.itemState & ODS_FOCUS) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -1, -1);
        DrawFocusRect(item.hDC, &focus);
    }
}

void Accept(Dialog& d) {
    const LRESULT index = SendMessageW(d.list_, LB_GETCURSEL, 0, 0);
    if (index < 0 || !d.items || static_cast<size_t>(index) >= d.items->size()) return;
    d.selected = (*d.items)[static_cast<size_t>(index)];
    d.accepted = true;
    d.done = true;
    PostMessageW(d.hwnd, WM_NULL, 0, 0);
}

void Finish(Dialog& d) {
    d.done = true;
    PostMessageW(d.hwnd, WM_NULL, 0, 0);
}

LRESULT CALLBACK ListProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR reference) {
    auto d = reinterpret_cast<Dialog*>(reference);
    if (message == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    if (message == WM_KEYDOWN && d) {
        if (wp == VK_RETURN) {
            Accept(*d);
            return 0;
        }
        if (wp == VK_ESCAPE) {
            Finish(*d);
            return 0;
        }
    }
    return DefSubclassProc(hwnd, message, wp, lp);
}

void Layout(Dialog& d) {
    RECT client{};
    GetClientRect(d.hwnd, &client);
    const int margin = Px(d.dpi, 20);
    const int buttonHeight = Px(d.dpi, 36);
    const int buttonWidth = Px(d.dpi, 108);
    const int gap = Px(d.dpi, 10);
    const int bottom = client.bottom - margin - buttonHeight;

    MoveWindow(d.hint_, margin, margin, client.right - margin * 2, Px(d.dpi, 22), TRUE);
    MoveWindow(d.list_, margin, margin + Px(d.dpi, 30), client.right - margin * 2, bottom - margin - Px(d.dpi, 38), TRUE);
    MoveWindow(d.cancel_, client.right - margin - buttonWidth, bottom, buttonWidth, buttonHeight, TRUE);
    MoveWindow(d.open_, client.right - margin - buttonWidth * 2 - gap, bottom, buttonWidth, buttonHeight, TRUE);
    MoveWindow(d.empty_, margin, bottom, client.right - margin * 2 - buttonWidth * 2 - gap * 2, buttonHeight, TRUE);
}

HWND CreateChild(Dialog& d, const wchar_t* type, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, d.hwnd,
                           reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
                           reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(d.hwnd, GWLP_HINSTANCE)), nullptr);
}

void Build(Dialog& d) {
    d.dpi = GetDpiForWindow(d.hwnd);
    if (!d.dpi) d.dpi = 96;
    d.palette = SystemUsesLightTheme() ? kLight : kDark;
    d.background = CreateSolidBrush(d.palette.background);
    d.field = CreateSolidBrush(d.palette.field);
    d.thumbWidth = Px(d.dpi, 128);
    d.thumbHeight = Px(d.dpi, 72);
    d.itemHeight = d.thumbHeight + Px(d.dpi, 20);

    d.bodyFont = CreateFontW(-MulDiv(10, d.dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    d.smallFont = CreateFontW(-MulDiv(9, d.dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    d.titleFont = CreateFontW(-MulDiv(13, d.dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

    d.hint_ = CreateChild(d, L"STATIC", L"从壁纸引擎创意工坊选壁纸：视频自己播放，场景 / 网页交给 Wallpaper Engine", SS_LEFT, 0);
    d.list_ = CreateChild(d, L"LISTBOX", L"",
                          LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP | WS_BORDER,
                          kIdList);
    d.empty_ = CreateChild(d, L"STATIC", L"", SS_LEFT, 0);
    d.open_ = CreateChild(d, L"BUTTON", L"设为壁纸(&O)", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK);
    d.cancel_ = CreateChild(d, L"BUTTON", L"取消", BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL);

    for (HWND control : {d.hint_, d.list_, d.empty_, d.open_, d.cancel_})
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(d.bodyFont), TRUE);
    SendMessageW(d.hint_, WM_SETFONT, reinterpret_cast<WPARAM>(d.smallFont), TRUE);

    if (d.items) {
        for (const auto& item : *d.items) SendMessageW(d.list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.title.c_str()));
        SendMessageW(d.list_, LB_SETCURSEL, 0, 0);
        const std::wstring count = L"共 " + std::to_wstring(d.items->size()) + L" 个视频壁纸";
        SetWindowTextW(d.empty_, count.c_str());
    }
    SendMessageW(d.list_, LB_SETITEMHEIGHT, 0, static_cast<LPARAM>(d.itemHeight));
    SetWindowSubclass(d.list_, ListProc, 1, reinterpret_cast<DWORD_PTR>(&d));
    Layout(d);
}

void Destroy(Dialog& d) {
    for (HBITMAP bitmap : d.thumbs)
        if (bitmap) DeleteObject(bitmap);
    d.thumbs.clear();
    for (HFONT font : {d.bodyFont, d.smallFont, d.titleFont})
        if (font) DeleteObject(font);
    if (d.background) DeleteObject(d.background);
    if (d.field) DeleteObject(d.field);
    d.bodyFont = d.smallFont = d.titleFont = nullptr;
    d.background = d.field = nullptr;
}

LRESULT CALLBACK Proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto d = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        d = static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        d->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
    }
    if (!d) return DefWindowProcW(hwnd, message, wp, lp);

    switch (message) {
    case WM_CREATE: Build(*d); return 0;
    case WM_SIZE: Layout(*d); return 0;
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd, &client);
        FillRect(reinterpret_cast<HDC>(wp), &client, d->background);
        return 1;
    }
    case WM_MEASUREITEM: {
        auto measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
        measure->itemHeight = static_cast<UINT>(d->itemHeight);
        return TRUE;
    }
    case WM_DRAWITEM: {
        auto draw = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (draw->CtlID == static_cast<UINT>(kIdList)) {
            PaintItem(*d, *draw);
            return TRUE;
        }
        return FALSE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, d->palette.muted);
        SetBkColor(dc, d->palette.background);
        return reinterpret_cast<LRESULT>(d->background);
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) Accept(*d);
        else if (LOWORD(wp) == IDCANCEL) Finish(*d);
        else if (LOWORD(wp) == static_cast<UINT>(kIdList) && HIWORD(wp) == LBN_DBLCLK) Accept(*d);
        return 0;
    case WM_CLOSE: Finish(*d); return 0;
    case WM_DESTROY: d->done = true; return 0;
    default: return DefWindowProcW(hwnd, message, wp, lp);
    }
}
} // namespace

bool ShowWorkshopLibrary(HWND owner, const std::vector<WorkshopItem>& items, WorkshopItem& selected) {
    if (items.empty()) return false;

    HINSTANCE instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE));
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = Proc;
        wc.hInstance = instance;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc)) return false;
        registered = true;
    }

    Dialog d;
    d.items = &items;
    d.thumbs.assign(items.size(), nullptr);
    d.attempted.assign(items.size(), false);

    const UINT dpi = GetDpiForWindow(owner);
    const int width = Px(dpi ? dpi : 96, 860);
    const int height = Px(dpi ? dpi : 96, 600);

    RECT anchor{};
    GetWindowRect(owner, &anchor);
    const int x = anchor.left + ((anchor.right - anchor.left) - width) / 2;
    const int y = anchor.top + ((anchor.bottom - anchor.top) - height) / 2;

    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kClassName, L"壁纸引擎库",
                                WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, width, height, owner, nullptr, instance, &d);
    if (!hwnd) {
        Destroy(d);
        return false;
    }

    EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(d.list_);

    MSG msg{};
    bool quitting = false;
    while (!d.done) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got == 0) { quitting = true; break; }   // WM_QUIT：必须还给外层循环，否则进程变僵尸
        if (got == -1) break;
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(owner)) EnableWindow(owner, TRUE);
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    Destroy(d);

    if (quitting) PostQuitMessage(static_cast<int>(msg.wParam));
    if (d.accepted) selected = d.selected;
    return d.accepted;
}
