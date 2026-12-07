#pragma once
// 与 Windows 无关的纯逻辑：输入相同，输出就相同，便于独立验证。
// 这里只放"能随便喂畸形输入"的东西；碰窗口、COM、文件系统的部分留在各自模块。
#include <algorithm>
#include <cmath>

// ── 播放决策 ────────────────────────────────────────────────────────────────
// 暂停是"多原因"模型：手动 / 锁屏 / 息屏 / 睡眠 / 遮挡 / 故障 各自独立参与判断，
// 恢复其中一个原因不代表其它原因已经消失。
struct PlaybackState {
    bool loaded{}, attached{}, manualPause{}, locked{}, displayOff{}, suspended{}, covered{}, failed{};
};

constexpr bool ShouldPlay(const PlaybackState& s, bool pauseCovered = true) noexcept {
    return s.loaded && s.attached && !s.manualPause && !s.locked && !s.displayOff && !s.suspended &&
           !(s.covered && pauseCovered) && !s.failed;
}

// 换壁纸时只清"这张壁纸本身"的字段。
// 不能写成 state_ = PlaybackState{}：那样会把手动暂停（--start-paused）、锁屏、
// 息屏、睡眠这些与壁纸无关的原因一起抹掉，表现为"启动即暂停在切到场景壁纸后失效"、
// "锁屏期间换壁纸后壁纸在锁屏时继续渲染"。
constexpr PlaybackState ResetWallpaperState(PlaybackState s) noexcept {
    s.loaded = false;
    s.attached = false;
    s.covered = false;
    s.failed = false;
    return s;
}

// ── 居中裁剪 ────────────────────────────────────────────────────────────────
struct Crop {
    float left{}, top{}, right{1}, bottom{1};
};

// 归一化源矩形。保证：四个值都在 [0,1]、left<right、top<bottom、没有 NaN。
// 非法输入（0、负数、NaN、inf、比值溢出）退化成"整幅画面"——把 NaN 或 0/0 交给
// TransferVideoFrame 会整帧黑屏，而且没有任何错误码可看。
inline Crop CenterCrop(double videoAspect, double screenAspect) noexcept {
    Crop c;
    if (!(videoAspect > 0) || !(screenAspect > 0)) return c; // 顺带挡掉 NaN
    if (!std::isfinite(videoAspect) || !std::isfinite(screenAspect)) return c;
    const double ratio =
        videoAspect > screenAspect ? screenAspect / videoAspect : videoAspect / screenAspect;
    if (!(ratio > 0) || ratio > 1) return c;
    const float inset = static_cast<float>((1 - ratio) / 2);
    if (!(inset >= 0) || inset >= 0.5f) return c;
    if (videoAspect > screenAspect) {
        c.left = inset;
        c.right = 1 - inset;
    } else {
        c.top = inset;
        c.bottom = 1 - inset;
    }
    return c;
}
