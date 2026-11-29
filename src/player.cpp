#include "player.h"
#include "diag.h"
#include "policy.h"
#include <mfreadwrite.h>
#include <d3d10.h>
#include <wrl/implements.h>
#include <filesystem>
#include <chrono>

namespace {
class MediaNotify final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFMediaEngineNotify> {
public:
    MediaNotify(HWND receiver, unsigned generation) : receiver_(receiver), generation_(generation) {}
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR p1, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_NOTIFYSTABLESTATE) {
            SetEvent(reinterpret_cast<HANDLE>(p1));
        } else if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY || event == MF_MEDIA_ENGINE_EVENT_ERROR ||
                   event == MF_MEDIA_ENGINE_EVENT_ENDED || event == MF_MEDIA_ENGINE_EVENT_FORMATCHANGE) {
            PostMessageW(receiver_, WM_MEDIA, event, generation_);
        }
        return S_OK;
    }
private:
    HWND receiver_;
    unsigned generation_;
};
void ValidateVideo(const std::wstring& path) {
    if (_wcsicmp(std::filesystem::path(path).extension().c_str(), L".mp4"))
        throw HrError(MF_E_INVALIDMEDIATYPE, "Only H.264 MP4 is supported");
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
        throw HrError(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "Video file not found");
    ComPtr<IMFAttributes> attrs;
    Check(MFCreateAttributes(&attrs, 1), "Create source attributes");
    Check(attrs->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE), "Disable source converters");
    ComPtr<IMFSourceReader> reader;
    Check(MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &reader), "Open MP4");
    ComPtr<IMFMediaType> type;
    Check(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &type), "Read video type");
    GUID subtype{};
    Check(type->GetGUID(MF_MT_SUBTYPE, &subtype), "Read video codec");
    if (subtype != MFVideoFormat_H264 && subtype != MFVideoFormat_H264_ES)
        throw HrError(MF_E_INVALIDMEDIATYPE, "Only H.264 video is supported");
}
}
void Player::Initialize(HWND surface, HWND receiver, unsigned generation) {
    Shutdown();
    surface_ = surface;
    receiver_ = receiver;
    generation_ = generation;
    frames_ = 0;
    firstPosted_ = false;
    stopping_ = playing_ = false;
    ComPtr<IDXGIFactory1> factory;
    Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Create DXGI factory");
    ComPtr<IDXGIAdapter1> selected;
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    for (UINT i = 0; !selected; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) break;
        if (!adapter) break;
        for (UINT j = 0; ; ++j) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(j, &output) == DXGI_ERROR_NOT_FOUND) break;
            if (!output) break;
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == primary) {
                selected = adapter;
                output_ = output;
                break;
            }
        }
    }
    if (!selected) throw HrError(DXGI_ERROR_NOT_FOUND, "Primary display adapter unavailable");
    DXGI_ADAPTER_DESC1 desc{};
    selected->GetDesc1(&desc);
    adapterName_ = desc.Description;
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    Check(D3D11CreateDevice(selected.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &device_, nullptr, &context_), "Create hardware D3D11 device");
    ComPtr<ID3D10Multithread> multithread;
    Check(context_.As(&multithread), "Enable D3D multithread protection");
    multithread->SetMultithreadProtected(TRUE);
    UINT token{};
    Check(MFCreateDXGIDeviceManager(&token, &manager_), "Create decoder device manager");
    Check(manager_->ResetDevice(device_.Get(), token), "Set decoder device");
    RECT bounds{};
    GetClientRect(surface_, &bounds);
    width_ = static_cast<UINT>(bounds.right);
    height_ = static_cast<UINT>(bounds.bottom);
    DXGI_SWAP_CHAIN_DESC1 swap{};
    swap.Width = width_;
    swap.Height = height_;
    swap.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    swap.SampleDesc.Count = 1;
    swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap.BufferCount = 2;
    swap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    swap.Scaling = DXGI_SCALING_STRETCH;
    swap.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    ComPtr<IDXGIFactory2> factory2;
    Check(factory.As(&factory2), "Query swap chain factory");
    Check(factory2->CreateSwapChainForHwnd(device_.Get(), surface_, &swap, nullptr, nullptr, &swapChain_), "Create wallpaper swap chain");
    factory2->MakeWindowAssociation(surface_, DXGI_MWA_NO_ALT_ENTER);
    ComPtr<IDXGIDevice1> latency;
    if (SUCCEEDED(device_.As(&latency))) latency->SetMaximumFrameLatency(1);
    ComPtr<IMFAttributes> attrs;
    Check(MFCreateAttributes(&attrs, 4), "Create engine attributes");
    notify_ = Microsoft::WRL::Make<MediaNotify>(receiver_, generation_);
    Check(attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify_.Get()), "Set media callback");
    Check(attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager_.Get()), "Enable accelerated decoding");
    Check(attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM), "Set GPU frame format");
    ComPtr<IMFMediaEngineClassFactory> engineFactory;
    Check(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&engineFactory)), "Create Media Engine factory");
    Check(engineFactory->CreateInstance(MF_MEDIA_ENGINE_FORCEMUTE, attrs.Get(), &engine_), "Create Media Engine");
    Check(engine_->SetMuted(TRUE), "Mute video");
    Check(engine_->SetLoop(TRUE), "Enable looping");
    Check(engine_->SetAutoPlay(FALSE), "Disable autoplay");
    renderThread_ = std::thread(&Player::RenderLoop, this);
}
void Player::LoadVideo(const std::wstring& path) {
    ValidateVideo(path);
    // BSTR 是 COM 使用的宽字符串；分配和释放必须配对。
    BSTR source = SysAllocString(path.c_str());
    if (!source) throw HrError(E_OUTOFMEMORY, "Allocate video path");
    HRESULT hr;
    {
        std::lock_guard lock(mutex_);
        hr = engine_->SetSource(source);
    }
    SysFreeString(source);
    Check(hr, "Load video");
}
void Player::SetPlaying(bool play) {
    {
        std::lock_guard lock(mutex_);
        if (!engine_ || playing_ == play) return;
        Check(play ? engine_->Play() : engine_->Pause(), play ? "Play video" : "Pause video");
        playing_ = play;
    }
    wake_.notify_all();
}
bool Player::HasVideo() {
    std::lock_guard lock(mutex_);
    return engine_ && engine_->HasVideo();
}
HRESULT Player::MediaError() {
    std::lock_guard lock(mutex_);
    ComPtr<IMFMediaError> error;
    if (!engine_ || FAILED(engine_->GetError(&error)) || !error) return E_FAIL;
    HRESULT code = error->GetExtendedErrorCode();
    return FAILED(code) ? code : MF_E_INVALIDMEDIATYPE;
}
HRESULT Player::RenderFrame() {
    LONGLONG timestamp{};
    HRESULT hr = engine_->OnVideoStreamTick(&timestamp);
    if (hr != S_OK) return hr; // 没有新帧，就不提交重复画面。
    RECT dest{};
    if (!GetClientRect(surface_, &dest)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (dest.right <= 0 || dest.bottom <= 0) return S_FALSE;
    if (width_ != static_cast<UINT>(dest.right) || height_ != static_cast<UINT>(dest.bottom)) {
        hr = swapChain_->ResizeBuffers(0, dest.right, dest.bottom, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) return hr;
        width_ = dest.right;
        height_ = dest.bottom;
    }
    DWORD x{}, y{};
    engine_->GetVideoAspectRatio(&x, &y);
    if (!x || !y) engine_->GetNativeVideoSize(&x, &y);
    const auto crop = CenterCrop(y ? static_cast<double>(x) / y : 1.0,
                                 static_cast<double>(width_) / height_);
    MFVideoNormalizedRect source{crop.left, crop.top, crop.right, crop.bottom};
    MFARGB border{0, 0, 0, 255};
    ComPtr<ID3D11Texture2D> buffer;
    hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&buffer));
    if (FAILED(hr)) return hr;
    hr = engine_->TransferVideoFrame(buffer.Get(), &source, &dest, &border);
    if (FAILED(hr)) return hr;
    if (!firstPosted_) {
        firstPosted_ = true;
        PostMessageW(receiver_, WM_FIRST_FRAME, 0, generation_);
    }
    hr = swapChain_->Present(0, 0);
    if (SUCCEEDED(hr) && hr != DXGI_STATUS_OCCLUDED) {
        ++frames_;
    }
    return hr;
}
void Player::RenderLoop() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    diag::SetStage(diag::RenderThread);
    // 线程里漏出的异常会走 std::terminate：进程当场消失、托盘图标残留、日志一行没有。
    // 所以整段包起来，异常降级成一次渲染错误上报。
    try {
        std::unique_lock lock(mutex_);
        while (!stopping_) {
            // 暂停时线程睡在条件变量上，不检查视频、不绘制、不轮询屏幕。
            wake_.wait(lock, [this] { return stopping_ || playing_; });
            if (stopping_) break;
            ComPtr<IDXGIOutput> output = output_;
            lock.unlock();
            const auto before = std::chrono::steady_clock::now();
            const HRESULT vblank = output ? output->WaitForVBlank() : E_FAIL;
            lock.lock();
            if (stopping_) break;
            // 驱动/显示器变化时，WaitForVBlank 可能立即返回；防止形成忙循环。
            if (FAILED(vblank) || std::chrono::steady_clock::now() - before < std::chrono::milliseconds(1))
                wake_.wait_for(lock, std::chrono::milliseconds(16), [this] { return stopping_ || !playing_; });
            if (stopping_ || !playing_) continue;
            HRESULT hr = RenderFrame();
            if (FAILED(hr)) {
                playing_ = false;
                if (engine_) engine_->Pause();
                PostMessageW(receiver_, WM_RENDER_ERROR, static_cast<WPARAM>(hr), generation_);
            }
        }
        lock.unlock();
    } catch (const std::exception& e) {
        diag::Mark(L"ERROR", L"渲染线程异常: " + diag::FromUtf8(e.what()));
        PostMessageW(receiver_, WM_RENDER_ERROR, static_cast<WPARAM>(E_UNEXPECTED), generation_);
    } catch (...) {
        diag::Mark(L"ERROR", L"渲染线程未知异常");
        PostMessageW(receiver_, WM_RENDER_ERROR, static_cast<WPARAM>(E_UNEXPECTED), generation_);
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
void Player::Shutdown() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        playing_ = false;
    }
    wake_.notify_all();
    if (renderThread_.joinable()) {
        try {
            renderThread_.join();
        } catch (const std::exception& e) {
            diag::Mark(L"WARN", L"渲染线程收尾失败: " + diag::FromUtf8(e.what()));
        }
    }
    try {
        if (engine_) engine_->Shutdown();
    } catch (...) {
        diag::Mark(L"WARN", L"关闭 Media Engine 失败");
    }
    engine_.Reset();
    notify_.Reset();
    manager_.Reset();
    swapChain_.Reset();
    output_.Reset();
    if (context_) {
        context_->ClearState();
        context_->Flush();
    }
    context_.Reset();
    device_.Reset();
}
