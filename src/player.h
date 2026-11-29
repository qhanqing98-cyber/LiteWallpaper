#pragma once
#include "common.h"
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
private:
    void RenderLoop();
    HRESULT RenderFrame(); // 调用者持有 mutex_，保护 engine_ 和 swapChain_。
    HWND surface_{}, receiver_{};
    unsigned generation_{};
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGISwapChain1> swapChain_;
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
    std::atomic<uint64_t> frames_{};
    std::wstring adapterName_;
};
