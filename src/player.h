#pragma once
#include "common.h"
#include "policy.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

class Player {
public:
    ~Player() { try { Shutdown(); } catch (...) {} } // 析构里漏出异常会直接 terminate
    void Initialize(HWND surface, HWND receiver, unsigned generation);
    void LoadVideo(const std::wstring& path);
    void SetPlaying(bool play);
    void Shutdown();
    HRESULT MediaError();
    bool HasVideo();
    uint64_t Frames() const { return frames_.load(); }
    std::wstring AdapterName() const { return adapterName_; }
    // 分项耗时（微秒累计 + 计数），只在 --duration/--smoke-test 收尾时写一行日志。
    // 用来回答"帧率上不去是卡在哪一步"，而不是靠外部 CPU 采样猜。
    // 全部字段是 atomic：渲染线程写、UI 线程（TestTick）在 join 之前读，
    // 普通变量在这里是数据竞争（docs/INVARIANTS.md C2）。
    struct Profile {
        std::atomic<uint64_t> tickUs{}, transferUs{}, presentUs{}, vblankUs{};
        std::atomic<uint64_t> noFrame{}, ticks{}, skipped{}, transfers{}, occluded{};
    };
    struct ProfileSnapshot {
        double tickUs{}, transferUs{}, presentUs{}, vblankUs{};
        uint64_t noFrame{}, ticks{}, skipped{}, transfers{}, occluded{};
    };
    ProfileSnapshot SnapshotProfile() const;
private:
    void RenderLoop();
    HRESULT RenderFrame(); // 调用者持有 mutex_，保护 engine_ 和 swapChain_。
    void ReleaseBackBuffer(); // 换尺寸/重载时必须先松手，否则 ResizeBuffers 会失败。
    Profile prof_{};
    HWND surface_{}, receiver_{};
    unsigned generation_{};
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID3D11Texture2D> backBuffer_; // 后缓冲每帧复用，不再每帧 GetBuffer
    ComPtr<IDXGIOutput> output_;
    ComPtr<IMFDXGIDeviceManager> manager_;
    ComPtr<IMFMediaEngine> engine_;
    ComPtr<IMFMediaEngineNotify> notify_;
    std::thread renderThread_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_{}, playing_{};
    bool firstPosted_{};
    UINT width_{}, height_{};
    // 用独立的标志位，而不是拿 Crop 的默认值当哨兵：Crop{} 是 {0,0,1,1}，
    // 它的 right > left 恒成立，没法区分"算过了"和"还没算"。用哨兵会让 CenterCrop
    // 永远不执行，16:9 视频铺到 21:9 屏上会被横向拉伸 33%（见 docs/INVARIANTS.md C1）。
    Crop crop_{};
    bool cropValid_{};
    double lastVideoAspect_{};
    std::atomic<uint64_t> frames_{};
    std::wstring adapterName_;
};
