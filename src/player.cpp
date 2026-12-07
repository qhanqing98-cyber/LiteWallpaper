#include "player.h"
#include "diag.h"
#include "text.h"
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
    backBuffer_.Reset();
    crop_ = Crop{};
    cropValid_ = false;
    lastVideoAspect_ = 0;
    // Profile 的字段是 atomic，不能整体赋值；逐个清零。
    for (auto* counter : {&prof_.tickUs, &prof_.transferUs, &prof_.presentUs, &prof_.vblankUs,
                          &prof_.noFrame, &prof_.ticks, &prof_.skipped, &prof_.transfers, &prof_.occluded})
        counter->store(0, std::memory_order_relaxed);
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
    // 窗口可能还没布局完（宽或高为 0）：交换链尺寸必须非零，先退到 1x1，
    // 首帧渲染时会按真实客户区 ResizeBuffers 一次。
    const UINT swapWidth = width_ ? width_ : 1;
    const UINT swapHeight = height_ ? height_ : 1;
    DXGI_SWAP_CHAIN_DESC1 swap{};
    swap.Width = swapWidth;
    swap.Height = swapHeight;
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
    const auto tickStart = std::chrono::steady_clock::now();
    HRESULT hr = engine_->OnVideoStreamTick(&timestamp);
    prof_.tickUs += static_cast<uint64_t>(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tickStart).count());
    if (hr != S_OK) { prof_.noFrame.fetch_add(1, std::memory_order_relaxed); return hr; } // 没有新帧，就不提交重复画面。
    RECT dest{};
    if (!GetClientRect(surface_, &dest)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (dest.right <= 0 || dest.bottom <= 0) return S_FALSE;
    if (width_ != static_cast<UINT>(dest.right) || height_ != static_cast<UINT>(dest.bottom)) {
        // ResizeBuffers 要求所有对后缓冲的引用都已释放，所以必须先松手再改尺寸。
        ReleaseBackBuffer();
        hr = swapChain_->ResizeBuffers(0, dest.right, dest.bottom, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) return hr;
        width_ = dest.right;
        height_ = dest.bottom;
        cropValid_ = false; // 窗口尺寸变了，裁剪要重算
    }
    // 后缓冲只在尺寸变化或首次渲染时取一次：GetBuffer 是 COM 往返，每帧都做等于
    // 每帧多一次引用计数与查询接口。
    if (!backBuffer_) {
        hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer_));
        if (FAILED(hr)) return hr;
    }
    // 宽高比只有换视频时才变：缓存起来，别每帧两次 Media Engine 调用。
    if (lastVideoAspect_ <= 0) {
        DWORD x{}, y{};
        engine_->GetVideoAspectRatio(&x, &y);
        if (!x || !y) engine_->GetNativeVideoSize(&x, &y);
        lastVideoAspect_ = (x && y) ? static_cast<double>(x) / y : 1.0;
        cropValid_ = false; // 换了视频，裁剪要重算
    }
    if (!cropValid_) {
        crop_ = CenterCrop(lastVideoAspect_, static_cast<double>(width_) / height_);
        cropValid_ = true;
        // 只在这一刻打一行：裁剪真的重算了才记，不刷屏。用来证明 CenterCrop
        // 确实被执行（INVARIANTS C1 是"它永远不会被调用"的 bug）。
        wchar_t probe[160]{};
        swprintf_s(probe, L"CROP video=%.3f screen=%.3f -> %.3f %.3f %.3f %.3f", lastVideoAspect_,
                   static_cast<double>(width_) / height_, crop_.left, crop_.top, crop_.right, crop_.bottom);
        diag::Mark(L"INFO", probe);
    }
    const MFVideoNormalizedRect source{crop_.left, crop_.top, crop_.right, crop_.bottom};
    const MFARGB border{0, 0, 0, 255};
    const auto transferStart = std::chrono::steady_clock::now();
    hr = engine_->TransferVideoFrame(backBuffer_.Get(), &source, &dest, &border);
    prof_.transferUs += static_cast<uint64_t>(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - transferStart).count());
    prof_.transfers.fetch_add(1, std::memory_order_relaxed);
    if (FAILED(hr)) return hr;
    if (!firstPosted_) {
        firstPosted_ = true;
        PostMessageW(receiver_, WM_FIRST_FRAME, 0, generation_);
    }
    const auto presentStart = std::chrono::steady_clock::now();
    hr = swapChain_->Present(0, 0);
    prof_.presentUs += static_cast<uint64_t>(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - presentStart).count());
    if (hr == DXGI_STATUS_OCCLUDED) prof_.occluded.fetch_add(1, std::memory_order_relaxed);
    if (SUCCEEDED(hr) && hr != DXGI_STATUS_OCCLUDED) {
        ++frames_;
    }
    return hr;
}
Player::ProfileSnapshot Player::SnapshotProfile() const {
    // 逐个 atomic 读取：渲染线程可能还在写（TestTick 在 join 之前就要数字），
    // 所以不能用整体拷贝，那样是数据竞争。
    ProfileSnapshot s;
    s.tickUs = static_cast<double>(prof_.tickUs.load(std::memory_order_relaxed));
    s.transferUs = static_cast<double>(prof_.transferUs.load(std::memory_order_relaxed));
    s.presentUs = static_cast<double>(prof_.presentUs.load(std::memory_order_relaxed));
    s.vblankUs = static_cast<double>(prof_.vblankUs.load(std::memory_order_relaxed));
    s.noFrame = prof_.noFrame.load(std::memory_order_relaxed);
    s.ticks = prof_.ticks.load(std::memory_order_relaxed);
    s.skipped = prof_.skipped.load(std::memory_order_relaxed);
    s.transfers = prof_.transfers.load(std::memory_order_relaxed);
    s.occluded = prof_.occluded.load(std::memory_order_relaxed);
    return s;
}
void Player::RenderLoop() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    diag::SetStage(diag::RenderThread);
    // 线程里漏出的异常会走 std::terminate：进程当场消失、托盘图标残留、日志一行没有。
    // 所以整段包起来，异常降级成一次渲染错误上报。
    try {
        std::unique_lock lock(mutex_);
        // 渲染节奏：vblank 决定"最早什么时候能上屏"，视频帧率决定"什么时候才有新帧"。
        // 原先每来一次 vblank 就 tick 一次 Media Engine，但 30fps 的视频在 144Hz 屏幕上
        // 有 82% 的 tick 都白跑（实测 ticks=2757 / frames=499，tick 占 CPU 的 54%）。
        // 这里按实测的帧间隔做自适应节流：还没到下一帧可能就绪的时间，就不去问引擎。
        auto lastFrame = std::chrono::steady_clock::time_point{};
        std::chrono::microseconds frameInterval{0};
        while (!stopping_) {
            // 暂停时线程睡在条件变量上，不检查视频、不绘制、不轮询屏幕。
            wake_.wait(lock, [this] { return stopping_ || playing_; });
            if (stopping_) break;
            ComPtr<IDXGIOutput> output = output_;
            lock.unlock();
            const auto before = std::chrono::steady_clock::now();
            const HRESULT vblank = output ? output->WaitForVBlank() : E_FAIL;
            // prof_ 只有渲染线程写、只有 join 之后的 UI 线程读，不需要额外加锁。
            prof_.vblankUs += static_cast<uint64_t>(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - before).count());
            prof_.ticks.fetch_add(1, std::memory_order_relaxed);
            lock.lock();
            if (stopping_) break;
            // 驱动/显示器变化时，WaitForVBlank 可能立即返回；防止形成忙循环。
            if (FAILED(vblank) || std::chrono::steady_clock::now() - before < std::chrono::milliseconds(1))
                wake_.wait_for(lock, std::chrono::milliseconds(16), [this] { return stopping_ || !playing_; });
            if (stopping_ || !playing_) {
                // 暂停会持续任意长的时间。恢复后如果还拿暂停前的 lastFrame 算"距上一帧多久"，
                // 差值会是一个巨大的数，节流永远不生效（实测 skipped=0，tick 又变回每帧一次）。
                // 所以一旦离开播放状态，就把节流状态清掉，恢复后重新学习帧间隔。
                lastFrame = std::chrono::steady_clock::time_point{};
                frameInterval = std::chrono::microseconds{0};
                continue;
            }
            // 自适应节流：已知帧间隔时，距上一帧还不到 80% 就不去问引擎。
            // 80% 是留的余量——问早一次没有代价（S_FALSE），问晚一次就丢一帧。
            const auto now = std::chrono::steady_clock::now();
            if (frameInterval.count() > 0 && now - lastFrame < frameInterval * 8 / 10) {
                prof_.skipped.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            const uint64_t beforeFrames = frames_.load(std::memory_order_relaxed);
            HRESULT hr = RenderFrame();
            const auto after = std::chrono::steady_clock::now();
            if (frames_.load(std::memory_order_relaxed) != beforeFrames) {
                if (frameInterval.count() > 0) {
                    // 指数滑动平均，抗抖动；夹在 1ms~200ms 之间防止被异常值带偏。
                    const auto observed =
                        std::chrono::duration_cast<std::chrono::microseconds>(after - lastFrame);
                    const auto blended = (frameInterval * 7 + observed * 3) / 10;
                    frameInterval = std::clamp(blended, std::chrono::microseconds(1000),
                                               std::chrono::microseconds(200000));
                } else if (lastFrame.time_since_epoch().count() != 0) {
                    // 第一次测到间隔：直接采纳，不做平滑（还没有历史值可平滑）。
                    const auto observed =
                        std::chrono::duration_cast<std::chrono::microseconds>(after - lastFrame);
                    frameInterval = std::clamp(observed, std::chrono::microseconds(1000),
                                               std::chrono::microseconds(200000));
                }
                lastFrame = after;
            }
            if (FAILED(hr)) {
                playing_ = false;
                if (engine_) engine_->Pause();
                PostMessageW(receiver_, WM_RENDER_ERROR, static_cast<WPARAM>(hr), generation_);
            }
        }
        lock.unlock();
    } catch (const std::exception& e) {
        diag::Mark(L"ERROR", L"渲染线程异常: " + text::FromUtf8(e.what()));
        PostMessageW(receiver_, WM_RENDER_ERROR, static_cast<WPARAM>(E_UNEXPECTED), generation_);
    } catch (...) {
        diag::Mark(L"ERROR", L"渲染线程未知异常");
        PostMessageW(receiver_, WM_RENDER_ERROR, static_cast<WPARAM>(E_UNEXPECTED), generation_);
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
void Player::ReleaseBackBuffer() {
    // ResizeBuffers 要求交换链的每个后缓冲引用都已释放，否则返回 DXGI_ERROR_INVALID_CALL，
    // 表现为换尺寸后整段黑屏（画面停在旧尺寸那一帧）。
    backBuffer_.Reset();
}

void Player::Shutdown() {    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        playing_ = false;
    }
    wake_.notify_all();
    if (renderThread_.joinable()) {
        try {
            renderThread_.join();
        } catch (const std::exception& e) {
            diag::Mark(L"WARN", L"渲染线程收尾失败: " + text::FromUtf8(e.what()));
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
    backBuffer_.Reset(); // 后缓冲持有交换链的引用，必须先放掉
    swapChain_.Reset();
    output_.Reset();
    if (context_) {
        context_->ClearState();
        context_->Flush();
    }
    context_.Reset();
    device_.Reset();
}
