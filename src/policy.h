#pragma once

// 与 Windows 无关的纯逻辑：输入相同，输出就相同，便于独立验证。
struct PlaybackState {
    bool loaded{}, attached{}, manualPause{}, locked{}, displayOff{}, suspended{}, covered{}, failed{};
};
constexpr bool ShouldPlay(const PlaybackState& s, bool pauseCovered = true) noexcept {
    return s.loaded && s.attached && !s.manualPause && !s.locked &&
           !s.displayOff && !s.suspended && !(s.covered && pauseCovered) && !s.failed;
}
struct Crop { float left{}, top{}, right{1}, bottom{1}; };
inline Crop CenterCrop(double videoAspect, double screenAspect) noexcept {
    Crop c;
    if (videoAspect <= 0 || screenAspect <= 0) return c;
    if (videoAspect > screenAspect) {
        const float width = static_cast<float>(screenAspect / videoAspect);
        c.left = (1 - width) / 2;
        c.right = 1 - c.left;
    } else {
        const float height = static_cast<float>(videoAspect / screenAspect);
        c.top = (1 - height) / 2;
        c.bottom = 1 - c.top;
    }
    return c;
}
