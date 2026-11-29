#pragma once
#include "common.h"
#include <functional>
#include <memory>
#include <string>

// 用 WebView2 + WebWallGL 把 Wallpaper Engine 的 scene / web 壁纸渲染到桌面图标后面。
// 视频壁纸仍走 D3D11 那条路，这里只负责网页/场景。
class WebWallpaper {
public:
    using ErrorHandler = std::function<void(const std::wstring&)>;
    using MessageHandler = std::function<void(const std::wstring&)>;

    WebWallpaper();
    ~WebWallpaper();
    WebWallpaper(const WebWallpaper&) = delete;
    WebWallpaper& operator=(const WebWallpaper&) = delete;

    // workshopRoot：创意工坊 content\431960 目录；projectId：单个壁纸的工坊 ID。
    // 创建是异步的，失败通过 onError 回报（首帧就绪后才显示窗口）。
    bool Play(HINSTANCE instance, const std::wstring& workshopRoot, const std::wstring& projectId,
              ErrorHandler onError, MessageHandler onMessage = nullptr);
    void Stop();
    bool Active() const;
    void Resize();

    // 全屏 / 锁屏 / 手动暂停时停掉渲染（省 GPU 与电量），恢复时接着画。
    void SetPaused(bool paused);
    void Reload();
    // 首帧是否已经出来：没出来之前不显示窗口，也不算"已就位"。
    bool Ready() const;

    struct Impl; // 实现细节，公开只为同文件里的窗口回调用

private:
    // 共享所有权：晚到的 WebView2 回调也持有一份，WebWallpaper 先被销毁时不会踩空。
    std::shared_ptr<Impl> impl_;
};
