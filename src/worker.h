#pragma once
// 找到"图标后面的那个 WorkerW"，全进程只有这一份实现。
//
// 原先 desktop.cpp 与 webhost.cpp 各抄了一份 FindWorker + 0x052C 触发逻辑
// （连 EnumWindows 回调都一模一样），两份还各持一个 static bool，导致
// PITFALLS #3 的"每进程最多一次"实际并不成立。这里合并成一份，闸门用
// WorkerGate（每个 Explorer 实例最多触发一次）。
#include "common.h"
#include "worker_gate.h"
#include <windows.h>

namespace worker {

struct Search {
    HWND worker{};
    DWORD explorer{};
};

inline BOOL CALLBACK FindWorkerProc(HWND top, LPARAM data) {
    auto& found = *reinterpret_cast<Search*>(data);
    if (!FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;
    HWND next = top;
    while ((next = FindWindowExW(nullptr, next, L"WorkerW", nullptr))) {
        DWORD pid{};
        GetWindowThreadProcessId(next, &pid);
        if (pid == found.explorer && !FindWindowExW(next, nullptr, L"SHELLDLL_DefView", nullptr)) {
            found.worker = next;
            return FALSE;
        }
    }
    return TRUE;
}

// 枚举所有顶层窗口，找 Explorer 拥有的、没有 SHELLDLL_DefView 子窗口的 WorkerW。
// 找到就复用；找不到才发一次 0x052C 让 Explorer 建一个，再找一次。
// 返回值可能是 nullptr（Explorer 不可用或消息被拒）。
inline HWND Find(HWND progman) {
    if (!progman) return nullptr;
    Search search;
    GetWindowThreadProcessId(progman, &search.explorer);
    EnumWindows(FindWorkerProc, reinterpret_cast<LPARAM>(&search));
    if (search.worker) return search.worker; // 已有现成的就复用，别再让 Explorer 新建

    // 只有确实没有现成 WorkerW 时才发。0x052C 每发一次 Explorer 就多一个窗口，
    // 所以闸门按 Explorer 实例（PID）计数，而不是"本进程永久只发一次"——
    // 后者会让 Explorer 重启后再也挂不上壁纸。
    static WorkerGate gate;
    if (!ShouldTriggerWorkerCreation(gate, static_cast<std::uint32_t>(search.explorer))) return nullptr;
    DWORD_PTR ignored{};
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_ABORTIFHUNG, 1000, &ignored);
    search.worker = nullptr;
    EnumWindows(FindWorkerProc, reinterpret_cast<LPARAM>(&search));
    return search.worker;
}

// Progman → WorkerW 一步到位。
inline HWND FindForDesktop() { return Find(FindWindowW(L"Progman", nullptr)); }

} // namespace worker
