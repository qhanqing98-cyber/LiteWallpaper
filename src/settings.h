#pragma once
#include "common.h"
#include "policy.h"

// 同一套操作 ID 供托盘菜单和设置窗口使用，避免两套播放逻辑。
constexpr UINT ID_CHOOSE = 100, ID_PAUSE = 101, ID_EXIT = 102;
constexpr UINT ID_SHOW_SETTINGS = 103, ID_HIDE_SETTINGS = 104, ID_RELOAD = 105;
constexpr UINT ID_PAUSE_COVERED = 106;

struct SettingsModel {
    std::wstring video, error;
    PlaybackState state;
    bool active{}, pauseCovered{true};
};
class SettingsView {
public:
    ~SettingsView();
    void Create(HWND parent);
    void Layout();
    void Update(const SettingsModel& model);
    bool HandleMessage(UINT message, WPARAM wp, LPARAM lp, LRESULT& result);
    void FocusPrimary() const;
private:
    HWND Add(const wchar_t* type, const wchar_t* text, DWORD style, UINT id = 0);
    void Fonts();
    void SetText(HWND control, const std::wstring& text);
    HWND parent_{}, heading_{}, subtitle_{}, status_{}, detail_{}, fileLabel_{}, filename_{}, path_{};
    HWND choose_{}, pause_{}, reload_{}, covered_{}, behavior_{}, error_{}, hide_{}, exit_{};
    HFONT bodyFont_{}, titleFont_{}, statusFont_{};
    HBRUSH background_{}, fieldBrush_{};
    UINT dpi_{96};
};
