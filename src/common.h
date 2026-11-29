#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <string>
#include <stdexcept>
#include <cstdio>
using Microsoft::WRL::ComPtr;
constexpr UINT WM_MEDIA = WM_APP + 1;
constexpr UINT WM_RENDER_ERROR = WM_APP + 2;
constexpr UINT WM_FIRST_FRAME = WM_APP + 3;
constexpr UINT WM_STATE_CHANGED = WM_APP + 4;
constexpr UINT WM_TRAY = WM_APP + 5;
constexpr UINT WM_START = WM_APP + 6;
constexpr UINT WM_SHOW_SETTINGS = WM_APP + 7;
constexpr UINT WM_WEB_EVENT = WM_APP + 8; // WebView2 回调 → UI 线程（载荷在 App::webEvents_ 里）
struct HrError : std::runtime_error {
    HRESULT code;
    HrError(HRESULT hr, const char* context) : std::runtime_error(context), code(hr) {}
};
inline void Check(HRESULT hr, const char* context) {
    if (FAILED(hr)) throw HrError(hr, context);
}
inline std::wstring Describe(const HrError& e) {
    wchar_t code[32]{};
    swprintf_s(code, L"0x%08X", static_cast<unsigned>(e.code));
    const std::string context = e.what();
    return std::wstring(context.begin(), context.end()) + L" (" + code + L")";
}
