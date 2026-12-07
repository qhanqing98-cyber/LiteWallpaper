#pragma once
// WorkerW 获取的"闸门"：什么时候才允许发 Explorer 的内部消息 0x052C。
//
// 历史事故（PITFALLS #3 / 提交 b03bf4c）：每发一次 0x052C，Explorer 就新建一个
// WorkerW。早期实现每次挂载都无条件发，连续切换几十次后系统里堆了 50+ 个隐藏
// WorkerW，桌面外壳卡到资源管理器打不开。
//
// 当时的修法是"每个进程最多发一次"，但那是两个模块（desktop.cpp 与 webhost.cpp）
// 各持一个 static bool，于是留下两个洞：
//   1) 两个 static 各自为政 —— 同一个进程仍可能发两次（先挂视频、再挂场景）；
//   2) Explorer 重启后标志永远是 true —— 再也不会发，壁纸从此挂不上，
//      而 README 承诺"Explorer 重启后尝试重新挂载"。
//
// 正确的闸门是"每个 Explorer 进程最多一次"：只有 Progman 换了新 PID（Explorer
// 重启）才重新允许触发。纯逻辑、无 Win32，所以可以随便测。
#include <cstdint>

struct WorkerGate {
    std::uint32_t pid{};      // 上次触发时 Progman 所属的进程
    bool triggered{};         // 这个 Explorer 进程是否已经收到过 0x052C
    unsigned sends{};         // 诊断用：本进程累计发过几次
};

// true = 这次应该发 0x052C；false = 别再发了（这个 Explorer 已经建过 WorkerW）。
// 调用前提：调用方已经确认没找到现成的 WorkerW（找到就直接复用，根本不该发消息）。
inline bool ShouldTriggerWorkerCreation(WorkerGate& gate, std::uint32_t explorerPid) {
    if (gate.pid != explorerPid) {
        gate.pid = explorerPid;
        gate.triggered = false; // 新 Explorer：上一轮建的 WorkerW 已经不在了
    }
    if (gate.triggered) return false;
    gate.triggered = true;
    ++gate.sends;
    return true;
}
