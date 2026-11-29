#pragma once
// 崩溃可观测性：进程被异常打断时，这是唯一还能留下痕迹的通道。
// 只依赖 Win32 与标准库，不持有任何 App 状态，可在任意线程调用，写同一个 engine.log。
#include <windows.h>
#include <shlobj.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>

namespace diag {

// 崩溃时最后经过的阶段：日志里带这一项，才能判断是渲染线程、回调还是退出流程出的问题。
enum Stage { Startup = 0, MessageLoop, MessageHandler, RenderThread, WebCallback, Shutdown, StageCount };
inline const char* const kStageNames[] = {"startup", "message-loop", "message-handler",
                                          "render-thread", "web-callback", "shutdown", "unknown"};

inline std::atomic<int>& CurrentStage() {
    static std::atomic<int> stage{Startup};
    return stage;
}
inline void SetStage(Stage stage) { CurrentStage().store(static_cast<int>(stage), std::memory_order_relaxed); }
inline const char* StageName() {
    const int stage = CurrentStage().load(std::memory_order_relaxed);
    return (stage >= 0 && stage < static_cast<int>(StageCount)) ? kStageNames[stage] : "unknown";
}

// engine.log 所在目录；App::Run 建好设置目录后立即写入。为空时现场推导，保证崩溃也有地方写。
inline std::wstring& LogDirectory() {
    static std::wstring directory;
    return directory;
}

inline std::string Utf8(const std::wstring& input) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), n, nullptr, nullptr);
    return out;
}
inline std::wstring FromUtf8(const std::string& input) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), n);
    return out;
}

// 崩溃路径上只能做最小动作：不抛异常、不解引用任何对象、写完立即 flush。
inline void Append(const std::wstring& line) {
    std::wstring directory = LogDirectory();
    if (directory.empty()) {
        PWSTR local{};
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &local))) {
            directory.assign(local);
            directory += L"\\LiteWallpaper";
            CoTaskMemFree(local);
        }
    }
    if (directory.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    std::ofstream out(std::filesystem::path(directory) / L"engine.log", std::ios::app);
    if (!out) return;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char stamp[64]{};
    sprintf_s(stamp, "%04u-%02u-%02u %02u:%02u:%02u ", now.wYear, now.wMonth, now.wDay,
              now.wHour, now.wMinute, now.wSecond);
    out << stamp << Utf8(line) << '\n';
    out.flush();
}

inline void Mark(const wchar_t* kind, const std::wstring& detail) {
    Append(std::wstring(kind ? kind : L"NOTE") + L" " + detail);
}

inline LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info) {
    DWORD code = 0;
    const void* address = nullptr;
    if (info && info->ExceptionRecord) {
        code = info->ExceptionRecord->ExceptionCode;
        address = info->ExceptionRecord->ExceptionAddress;
    }
    wchar_t module[MAX_PATH]{};
    HMODULE faulting{};
    if (address &&
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(address), &faulting) &&
        faulting) {
        GetModuleFileNameW(faulting, module, MAX_PATH);
    }
    wchar_t line[512]{};
    swprintf_s(line, L"CRASH code=0x%08X address=%p module=%s stage=%s", static_cast<unsigned>(code), address,
               module[0] ? module : L"(未知)", FromUtf8(StageName()).c_str());
    Append(line);
    return EXCEPTION_EXECUTE_HANDLER; // 记录完就让进程正常终止，后续交给 Windows 错误报告
}

inline void TerminateHandler() {
    // 先落盘保底信息：在 MSVC 上，异常还在飞行时就 rethrow_exception 可能直接 fail-fast，
    // 所以"是哪一类问题、卡在哪个阶段"必须写到前面。
    Append(L"TERMINATE 未捕获的 C++ 异常 stage=" + FromUtf8(StageName()));
    if (std::exception_ptr pending = std::current_exception(); pending) {
        try {
            std::rethrow_exception(pending);
        } catch (const std::exception& e) {
            Append(L"TERMINATE 异常内容: " + FromUtf8(e.what()));
        } catch (...) {
            Append(L"TERMINATE 异常内容: 非标准异常");
        }
    }
    std::abort();
}

inline void InstallHandlers() {
    ::SetUnhandledExceptionFilter(&CrashFilter);
    std::set_terminate(&TerminateHandler);
}

} // namespace diag
