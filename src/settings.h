#pragma once
#include "common.h"
#include "policy.h"

// 同一套操作 ID 供托盘菜单和设置窗口使用，避免两套播放逻辑。
constexpr UINT ID_CHOOSE = 100, ID_PAUSE = 101, ID_EXIT = 102;
constexpr UINT ID_SHOW_SETTINGS = 103, ID_HIDE_SETTINGS = 104, ID_RELOAD = 105;
constexpr UINT ID_PAUSE_COVERED = 106, ID_CHOOSE_LIBRARY = 107;

// 读取系统深浅色偏好（HKCU AppsUseLightTheme，默认浅色）。
bool SystemUsesLightTheme();

struct SettingsModel {
    std::wstring video, error;
    PlaybackState state;
    bool active{}, pauseCovered{true}, web{false};
};
class SettingsView {
public:
    ~SettingsView();
    void Create(HWND parent);
    void Layout();
    void Update(const SettingsModel& model);
    bool HandleMessage(UINT message, WPARAM wp, LPARAM lp, LRESULT& result);
    void FocusPrimary() const;
    void ApplyTheme(bool dark); // 深浅色切换：画刷、DWM 标题栏、控件深色样式
private:
    HWND Add(const wchar_t* type, const wchar_t* text, DWORD style, UINT id = 0);
    void Fonts();
    void SetText(HWND control, const std::wstring& text);
    void PaintDot(const DRAWITEMSTRUCT& item) const;
    void PaintTextButton(const DRAWITEMSTRUCT& item) const;
    // 状态点语义：0 未就绪 / 1 播放 / 2 暂停 / 3 故障，颜色在绘制时按主题取。
    enum class DotState { Idle, Playing, Paused, Failed };
    HWND parent_{}, heading_{}, subtitle_{}, status_{}, dot_{}, detail_{}, fileLabel_{}, filename_{}, path_{};
    HWND choose_{}, library_{}, pause_{}, reload_{}, progress_{}, covered_{}, behavior_{}, error_{}, hide_{}, exit_;
    HFONT bodyFont_{}, titleFont_{}, statusFont_{};
    HBRUSH background_{}, fieldBrush_{};
    UINT dpi_{96};
    bool dark_{}, emptyState_{true};
    DotState dotState_{DotState::Idle};
    struct Palette {
        COLORREF background, field, ink, muted, accent, error, amber;
    } palette_{};
};
