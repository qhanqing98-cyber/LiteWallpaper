// 属性测试：创意工坊 project.json 的顶层字段解析（src/workshop_parse.h）。
//
// 来源：PITFALLS #2 / 6bc139f。project.json 里 general.properties.<名>.type 也是 "type"，
// 而且排在顶层 "type" 之前。早期实现"找第一个匹配"，把所有壁纸都判成非 video 全部跳过。
// 那次只补了一条手写用例；这里把它变成随机化性质：无论嵌套多少层、嵌套里放什么，
// 都必须只认顶层。
#include "policy.h"
#include "property.h"
#include "statefile.h"
#include "worker_gate.h"
#include "workshop_parse.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

// ── 生成器 ──────────────────────────────────────────────────────────────────
struct StateCase {
    PlaybackState s;
    bool pauseCovered{};
    std::string Describe() const {
        return std::string("loaded=") + (s.loaded ? "1" : "0") + " attached=" + (s.attached ? "1" : "0") +
               " manual=" + (s.manualPause ? "1" : "0") + " locked=" + (s.locked ? "1" : "0") +
               " displayOff=" + (s.displayOff ? "1" : "0") + " suspended=" + (s.suspended ? "1" : "0") +
               " covered=" + (s.covered ? "1" : "0") + " failed=" + (s.failed ? "1" : "0") +
               " pauseCovered=" + (pauseCovered ? "1" : "0");
    }
};

StateCase RandomState(prop::Rng& rng) {
    StateCase c;
    c.s.loaded = rng.Flag();
    c.s.attached = rng.Flag();
    c.s.manualPause = rng.Flag(35);
    c.s.locked = rng.Flag(30);
    c.s.displayOff = rng.Flag(25);
    c.s.suspended = rng.Flag(25);
    c.s.covered = rng.Flag(40);
    c.s.failed = rng.Flag(20);
    c.pauseCovered = rng.Flag(70);
    return c;
}

struct AspectCase {
    double video{}, screen{};
    std::string Describe() const { return std::to_string(video) + " x " + std::to_string(screen); }
};

AspectCase RandomAspect(prop::Rng& rng) {
    return AspectCase{rng.HostileReal(0.05, 8.0), rng.HostileReal(0.05, 8.0)};
}

// ── I1. 暂停是"多原因"模型 ─────────────────────────────────────────────────
// 来源：README / CODE_GUIDE 承诺"恢复一个原因不代表其它原因消失"。原测试只逐条试了
// 一遍，没验证"多条原因同时成立、只解除其中一条"这个组合。
void PauseReasonsAreIndependent(prop::Suite& suite) {
    suite.ForAll<StateCase>("I1 任一暂停原因成立就不播（遮挡受开关控制）", 4000, 0x1A2B3C, RandomState,
        [](const StateCase& c) -> std::string {
            const bool blocked = !c.s.loaded || !c.s.attached || c.s.manualPause || c.s.locked ||
                                 c.s.displayOff || c.s.suspended || (c.s.covered && c.pauseCovered) ||
                                 c.s.failed;
            const bool got = ShouldPlay(c.s, c.pauseCovered);
            if (got == !blocked) return {};
            return got ? "该暂停却在播放" : "该播放却暂停了";
        });
    suite.ForAll<StateCase>("I1b 只解除一个原因不能越过其它原因", 4000, 0x5D6E7F, RandomState,
        [](const StateCase& c) -> std::string {
            const bool others = c.s.manualPause || c.s.locked || c.s.displayOff || c.s.suspended ||
                                (c.s.covered && c.pauseCovered) || c.s.failed;
            if (!others) return {};
            PlaybackState freed = c.s;
            freed.loaded = freed.attached = true;
            if (!ShouldPlay(freed, c.pauseCovered)) return {};
            return "其它原因还在，却判成可以播放";
        });
    suite.ForAll<StateCase>("I1c 遮挡开关只影响遮挡，不影响其它原因", 4000, 0x9C0D1E, RandomState,
        [](const StateCase& c) -> std::string {
            if (c.s.failed || c.s.manualPause || c.s.locked || c.s.displayOff || c.s.suspended) return {};
            PlaybackState s = c.s;
            s.loaded = s.attached = true;
            const bool on = ShouldPlay(s, true);
            const bool off = ShouldPlay(s, false);
            if (!off) return "关掉遮挡开关后仍不播";
            if (!s.covered && on != off) return "没有被遮挡时开关改变了结果";
            if (s.covered && on) return "被遮挡且开关打开却仍在播放";
            return {};
        });
}

// ── I2. 裁剪矩形始终是合法的归一化矩形 ─────────────────────────────────────
// 来源：player.cpp 里 GetVideoAspectRatio 返回 0/0 时，CenterCrop 算出 0/0 = NaN 的
// inset，MFVideoNormalizedRect 带着 NaN 进 TransferVideoFrame，整帧黑屏且没有错误码。
void CropIsAlwaysWellFormed(prop::Suite& suite) {
    suite.ForAll<AspectCase>("I2 裁剪矩形在 [0,1] 内、left<right、top<bottom、非 NaN", 20000, 0x2C3D4E,
        RandomAspect,
        [](const AspectCase& c) -> std::string {
            const Crop crop = CenterCrop(c.video, c.screen);
            auto bad = [](float v) { return !(v >= 0.0f && v <= 1.0f); }; // NaN 也会命中
            if (bad(crop.left) || bad(crop.top) || bad(crop.right) || bad(crop.bottom))
                return "有值越界或为 NaN";
            if (!(crop.left < crop.right) || !(crop.top < crop.bottom)) return "矩形退化或反向";
            return {};
        });
    suite.ForAll<AspectCase>("I2b 合法输入下裁剪保持画面比例", 8000, 0x3E4F50,
        [](prop::Rng& rng) { return AspectCase{rng.Real(0.2, 6.0), rng.Real(0.2, 6.0)}; },
        [](const AspectCase& c) -> std::string {
            const Crop crop = CenterCrop(c.video, c.screen);
            const double kept = (crop.right - crop.left) / (crop.bottom - crop.top);
            const double want = c.screen / c.video;
            if (std::abs(kept - want) > 1e-3 * want) return "裁剪后的比例与屏幕不一致";
            return {};
        });
    suite.Example("I2c 0/0 的宽高比退化成整幅画面而不是 NaN", AspectCase{0.0, 0.0},
        [](const AspectCase& c) -> std::string {
            const Crop crop = CenterCrop(c.video, c.screen);
            if (crop.left == 0 && crop.top == 0 && crop.right == 1 && crop.bottom == 1) return {};
            return "非法输入没有退化成整幅画面";
        });
    suite.Example("I2d inf 宽高比不会产生 NaN",
        AspectCase{std::numeric_limits<double>::infinity(), 1.0}, [](const AspectCase& c) -> std::string {
            const Crop crop = CenterCrop(c.video, c.screen);
            if (crop.left == 0 && crop.top == 0 && crop.right == 1 && crop.bottom == 1) return {};
            return "inf 输入没有退化成整幅画面";
        });
}

// ── I3. video.txt 的格式往返 ────────────────────────────────────────────────
// 来源：00a96b2 把 video.txt 从"一行路径"改成"三行 kind/path/title"，承诺兼容旧格式。
void SavedWallpaperRoundTrips(prop::Suite& suite) {
    struct Case {
        std::wstring kind, path, title;
        std::string Describe() const {
            return "kind/path/title 长度 " + std::to_string(kind.size()) + "/" + std::to_string(path.size()) +
                   "/" + std::to_string(title.size());
        }
    };
    suite.ForAll<Case>("I3 合法输入往返后字段不变", 4000, 0x6A7B8C,
        [](prop::Rng& rng) {
            auto clean = [&](size_t maxLen) {
                std::wstring s = rng.Text(maxLen, false);
                s.erase(std::remove(s.begin(), s.end(), L'\n'), s.end());
                s.erase(std::remove(s.begin(), s.end(), L'\r'), s.end());
                return s;
            };
            return Case{clean(4), clean(24), clean(24)};
        },
        [](const Case& c) -> std::string {
            const std::string bytes = FormatSavedWallpaper(c.kind, c.path, c.title);
            const SavedWallpaper back = ParseSavedWallpaper(bytes);
            const std::wstring kind = (c.kind == L"scene" || c.kind == L"web") ? c.kind : L"video";
            if (back.legacy) return "新格式被当成了旧格式";
            if (back.kind != kind) return "kind 不一致";
            if (back.path != c.path) return "path 不一致";
            if (kind == L"video" && !back.title.empty()) return "video 不应写出 title";
            if (kind != L"video" && back.title != c.title) return "title 不一致";
            return {};
        });
    suite.Example("I3b 旧格式单行路径仍能恢复", std::string("D:\\壁纸\\测试.mp4"),
        [](const std::string& bytes) -> std::string {
            const SavedWallpaper back = ParseSavedWallpaper(bytes);
            if (!back.legacy) return "旧格式没被识别成 legacy";
            if (back.path != L"D:\\壁纸\\测试.mp4") return "旧格式路径读错";
            if (back.scene()) return "旧格式不该判成场景壁纸";
            return {};
        });
    suite.ForAll<std::string>("I3c 畸形文件不崩溃、不产生半截状态", 6000, 0x7B8C9D,
        [](prop::Rng& rng) { return rng.Bytes(64); },
        [](const std::string& bytes) -> std::string {
            const SavedWallpaper back = ParseSavedWallpaper(bytes);
            if (back.scene() && back.path.empty()) return "判成场景壁纸却没有路径";
            if (back.kind == L"video" && back.legacy) return "既像新格式又像旧格式";
            return {};
        });
}

// ── I4. 0x052C 不泄漏 WorkerW ───────────────────────────────────────────────
// 来源：PITFALLS #3 / b03bf4c。每发一次 0x052C，Explorer 就多一个 WorkerW。
// 当时的修法是"每个进程最多发一次"，但那是 desktop.cpp 与 webhost.cpp 各自一个
// static bool：① 两个闸门互不知情，同一进程仍可能发两次；② Explorer 重启后闸门
// 永久关闭，壁纸再也挂不上。正确的性质是"每个 Explorer 实例最多触发一次"。
// 注意 Explorer 实例 ≠ PID：Windows 会回收 PID，重启后可能拿到同一个号，所以判据是
// "同一段连续相同 PID 的区间内最多一次"。
void WorkerWNeverLeaks(prop::Suite& suite) {
    struct Case {
        std::vector<std::uint32_t> pids;
        std::string Describe() const {
            std::string out = "pid 序列:";
            for (auto pid : pids) out += " " + std::to_string(pid);
            return out;
        }
    };
    suite.ForAll<Case>("I4 同一段 Explorer 实例最多触发一次 0x052C", 4000, 0x8C9DAE,
        [](prop::Rng& rng) {
            Case c;
            const int events = rng.Range(1, 40);
            std::uint32_t pid = static_cast<std::uint32_t>(rng.Range(1, 4));
            for (int i = 0; i < events; ++i) {
                if (rng.Flag(12)) pid = static_cast<std::uint32_t>(rng.Range(1, 9)); // Explorer 重启
                c.pids.push_back(pid);
            }
            return c;
        },
        [](const Case& c) -> std::string {
            WorkerGate gate;
            int firedInRun = 0;
            for (size_t i = 0; i < c.pids.size(); ++i) {
                if (i == 0 || c.pids[i] != c.pids[i - 1]) firedInRun = 0;
                if (!ShouldTriggerWorkerCreation(gate, c.pids[i])) continue;
                if (++firedInRun > 1)
                    return "同一段 Explorer 实例（pid " + std::to_string(c.pids[i]) + "）触发了 " +
                           std::to_string(firedInRun) + " 次，会多出 WorkerW";
            }
            return {};
        });
    suite.Example("I4b Explorer 换 PID 后重新允许触发", std::vector<std::uint32_t>{100, 100, 200, 200},
        [](const std::vector<std::uint32_t>& pids) -> std::string {
            WorkerGate gate;
            std::vector<bool> fired;
            for (auto pid : pids) fired.push_back(ShouldTriggerWorkerCreation(gate, pid));
            const std::vector<bool> want{true, false, true, false};
            if (fired != want) return "Explorer 重启后没有重新允许触发（壁纸会挂不上）";
            return {};
        });
    suite.Example("I4c 两个模块共用一个闸门时也只发一次", std::vector<std::uint32_t>{7, 7},
        [](const std::vector<std::uint32_t>& pids) -> std::string {
            WorkerGate shared;
            int sends = 0;
            for (auto pid : pids) sends += ShouldTriggerWorkerCreation(shared, pid) ? 1 : 0;
            if (sends != 1) return "共用闸门后仍发了 " + std::to_string(sends) + " 次";
            return {};
        });
}

// ── I5. project.json 只认顶层字段 ───────────────────────────────────────────
// 来源：PITFALLS #2 / 6bc139f。嵌套对象里的 "type" 排在顶层之前，找第一个匹配会把
// 所有壁纸判成非 video 而全部跳过。
void WorkshopJsonReadsTopLevelOnly(prop::Suite& suite) {
    // 生成器：构造一个顶层对象，其中 key 可能出现多次（顶层 / 嵌套 / 数组里）。
    struct JsonCase {
        std::wstring json, key, want;
        bool expectFound{};
        std::string Describe() const {
            // 反例只用长度与是否找到来描述：宽字符串里有控制字符，直接打印反而看不清。
            return "json长度=" + std::to_string(json.size()) + " 期望找到=" +
                   (expectFound ? "是" : "否");
        }
    };
    suite.ForAll<JsonCase>("I5 嵌套里同名 key 不影响顶层取值", 6000, 0xAB0C1D,
        [](prop::Rng& rng) {
            JsonCase c;
            c.key = L"type";
            c.want = L"video";
            const int depth = rng.Range(1, 3);
            std::wstring nested;
            for (int i = 0; i < depth; ++i) nested += L"{\"type\":\"color\",\"value\":\"0.1 0.2 0.3\"},";
            // 一半概率把嵌套放在顶层 key 之前（正是当年出事的顺序）
            if (rng.Flag(70))
                c.json = L"{\"general\":{\"properties\":{" + nested + L"}},\"type\":\"video\"}";
            else
                c.json = L"{\"type\":\"video\",\"general\":{\"properties\":{" + nested + L"}}}";
            c.expectFound = true;
            return c;
        },
        [](const JsonCase& c) -> std::string {
            std::wstring value;
            const bool found = JsonTopLevelString(c.json, c.key.c_str(), value);
            if (found != c.expectFound) return "顶层字段没找到";
            if (found && value != c.want) return "取到了嵌套里的值（把所有壁纸判成非 video）";
            return {};
        });
    // 数组里的同名 key 也不能被误取。
    suite.Example("I5b 数组里的同名 key 不被误取",
        JsonCase{L"{\"list\":[{\"type\":\"web\"}],\"type\":\"video\"}", L"type", L"video", true},
        [](const JsonCase& c) -> std::string {
            std::wstring value;
            if (!JsonTopLevelString(c.json, c.key.c_str(), value)) return "没找到顶层 type";
            if (value != L"video") return "取到了数组里的值";
            return {};
        });
    // 转义字符串里的引号不能把解析器带偏。
    suite.Example("I5c 字符串里的花括号与引号不影响层级",
        JsonCase{L"{\"title\":\"a{b}\\\"c\",\"type\":\"scene\"}", L"type", L"scene", true},
        [](const JsonCase& c) -> std::string {
            std::wstring value;
            if (!JsonTopLevelString(c.json, c.key.c_str(), value)) return "没找到顶层 type";
            if (value != L"scene") return "被字符串内容带偏了";
            return {};
        });
    // 畸形 JSON 只能返回 false，不能越界/崩。
    suite.ForAll<std::wstring>("I5d 畸形 JSON 只返回 false，不崩溃", 20000, 0xBC1D2E,
        [](prop::Rng& rng) {
            std::wstring s = rng.Text(40);
            // 一半概率保留 JSON 骨架字符，让输入更接近"半截文件"
            if (rng.Flag(60)) {
                const std::wstring alphabet = L"{}[]\":,\\ \t\n0123456789abcdefunrt";
                s.clear();
                const int n = rng.Range(0, 40);
                for (int i = 0; i < n; ++i) s.push_back(alphabet[rng.Range(0, static_cast<int>(alphabet.size()) - 1)]);
            }
            return s;
        },
        [](const std::wstring& json) -> std::string {
            std::wstring value;
            const bool found = JsonTopLevelString(json, L"type", value);
            // 只要求不崩、不返回越界内存；找到的值必须是输入里真实存在的子串。
            if (found && json.find(value) == std::wstring::npos && !value.empty())
                return "返回了输入里不存在的值";
            return {};
        });
}

// ── I6. 换壁纸不清除与壁纸无关的暂停原因 ───────────────────────────────────
// 来源：审计反例 C4。`state_ = PlaybackState{}` 会把 manualPause（--start-paused）、
// locked、displayOff、suspended 一起抹掉：用户要求"启动即暂停"，切到场景壁纸却立刻开播；
// 锁屏期间换壁纸会让壁纸在锁屏时继续渲染。
// 修复是 App::ResetWallpaperState() 只清 loaded/attached/covered/failed。
// 这里把"只清哪些字段"写成纯函数并测试，防止以后又退回整块重置。
void WallpaperSwitchKeepsExternalReasons(prop::Suite& suite) {
    struct Case {
        PlaybackState before;
        std::string Describe() const {
            return std::string("manual=") + (before.manualPause ? "1" : "0") + " locked=" +
                   (before.locked ? "1" : "0") + " displayOff=" + (before.displayOff ? "1" : "0") +
                   " suspended=" + (before.suspended ? "1" : "0") + " loaded=" +
                   (before.loaded ? "1" : "0") + " attached=" + (before.attached ? "1" : "0") +
                   " covered=" + (before.covered ? "1" : "0") + " failed=" + (before.failed ? "1" : "0");
        }
    };
    suite.ForAll<Case>("I6 换壁纸只清壁纸字段，保留手动暂停/锁屏/息屏/睡眠", 4000, 0xCD2E3F,
        [](prop::Rng& rng) { return Case{RandomState(rng).s}; },
        [](const Case& c) -> std::string {
            const PlaybackState after = ::ResetWallpaperState(c.before);
            if (after.manualPause != c.before.manualPause) return "手动暂停被换壁纸清掉了";
            if (after.locked != c.before.locked) return "锁屏状态被换壁纸清掉了";
            if (after.displayOff != c.before.displayOff) return "息屏状态被换壁纸清掉了";
            if (after.suspended != c.before.suspended) return "睡眠状态被换壁纸清掉了";
            if (after.loaded || after.attached || after.covered || after.failed)
                return "壁纸相关字段没有清干净";
            return {};
        });
    // 定值回归：--start-paused + 场景壁纸。
    suite.Example("I6b --start-paused 切到场景壁纸后仍然暂停",
        Case{PlaybackState{true, true, true, false, false, false, false, false}},
        [](const Case& c) -> std::string {
            const PlaybackState after = ::ResetWallpaperState(c.before);
            if (!after.manualPause) return "启动即暂停在切壁纸后失效了";
            return {};
        });
}

// ── I7. 裁剪矩形的"已计算"标志不能用 Crop 默认值当哨兵 ─────────────────────
// 来源：审计反例 C1，这是本次改动自己引入的 bug。
// Crop{} 的默认值是 {left:0, top:0, right:1, bottom:1}，它的 right > left 恒成立。
// 若用 `if (!(crop.right > crop.left)) 才计算` 当哨兵，CenterCrop 永远不会被调用：
// 16:9 视频铺到 21:9 屏上会横向拉伸 33%，与"等比例铺满·居中裁剪"的文案矛盾。
// 这里复刻 RenderFrame 的缓存决策，断言裁剪一定被真正算出来。
void CropNeedsExplicitValidFlag(prop::Suite& suite) {
    struct Cache {
        Crop crop{};
        bool valid{};
    };
    // 正确的决策（对应 player.cpp 现在用 cropValid_ 的写法）。
    auto resolve = [](Cache& c, double videoAspect, double screenAspect) {
        if (!c.valid) {
            c.crop = CenterCrop(videoAspect, screenAspect);
            c.valid = true;
        }
        return c.crop;
    };
    struct AspectPair {
        double video{}, screen{};
        std::string Describe() const { return std::to_string(video) + " x " + std::to_string(screen); }
    };
    suite.ForAll<AspectPair>("I7 独立 bool 作哨兵时裁剪一定被真正算出来", 4000, 0xDE3F40,
        [](prop::Rng& rng) { return AspectPair{rng.Real(0.2, 6.0), rng.Real(0.2, 6.0)}; },
        [&](const AspectPair& a) -> std::string {
            Cache cache; // 初始 valid=false，与 Player::Initialize 一致
            const Crop crop = resolve(cache, a.video, a.screen);
            const double kept = (crop.right - crop.left) / (crop.bottom - crop.top);
            const double want = a.screen / a.video;
            if (std::abs(kept - want) > 1e-3 * want) return "裁剪没有被真正执行（画面会被拉伸）";
            return {};
        });
    // 反证：Crop{} 的默认值无法区分"算过了"和"没算"——所以它不能当哨兵。
    suite.Example("I7b Crop{} 的 right>left 恒成立，不能当\"未计算\"的哨兵", Cache{},
        [](const Cache& c) -> std::string {
            // 这个断言描述的是"为什么不能用它当哨兵"：默认值看起来就像算好的。
            if (!(c.crop.right > c.crop.left))
                return "Crop{} 的 right 不大于 left，说明哨兵本身可用（前提变了，需重新审视）";
            if (c.valid) return "默认状态不该是 valid";
            return {};
        });
    // 21:9 屏 + 16:9 视频：视频比屏幕窄，必须裁掉上下，而不是横向拉伸。
    suite.Example("I7c 16:9 视频在 21:9 屏上裁上下而不是拉伸",
        AspectPair{1920.0 / 1080.0, 2560.0 / 1080.0},
        [](const AspectPair& a) -> std::string {
            const Crop crop = CenterCrop(a.video, a.screen);
            if (!(crop.top > 0.0f) || !(crop.bottom < 1.0f)) return "没有裁掉上下（画面会被纵向拉伸）";
            if (crop.left != 0.0f || crop.right != 1.0f) return "不该裁左右";
            return {};
        });
    // 反向：21:9 视频铺 16:9 屏，必须裁左右。
    suite.Example("I7d 21:9 视频在 16:9 屏上裁左右而不是拉伸",
        AspectPair{2560.0 / 1080.0, 1920.0 / 1080.0},
        [](const AspectPair& a) -> std::string {
            const Crop crop = CenterCrop(a.video, a.screen);
            if (!(crop.left > 0.0f) || !(crop.right < 1.0f)) return "没有裁掉左右（画面会被横向拉伸）";
            if (crop.top != 0.0f || crop.bottom != 1.0f) return "不该裁上下";
            return {};
        });
}

// ── I8. 解析失败时不留半截结果 ─────────────────────────────────────────────
// 来源：审计反例 C9。`readString` 扫到文件末尾仍未闭合时 return false，但 `out`
// 里已经塞进了读到的字符。`workshop.cpp` 有几处忽略了返回值，于是半截标题
// （"Cyberpunk" 来自 "Cyberpunk\nRain" 的未闭合版本）会被当成有效值显示。
void JsonFailureLeavesNoPartialValue(prop::Suite& suite) {
    // 未闭合字符串：必须返回 false，且出参保持为空。
    suite.Example("I8 未闭合字符串不留下半截值", std::wstring(L"{\"title\":\"abc"),
        [](const std::wstring& json) -> std::string {
            std::wstring value = L"哨兵"; // 调用方没清空过的情况
            const bool found = JsonTopLevelString(json, L"title", value);
            if (found) return "未闭合的字符串被判成解析成功";
            if (!value.empty()) return "解析失败却留下了半截值：" + std::to_string(value.size()) + " 个字符";
            return {};
        });
    // 随机截断：在合法 JSON 的任意位置砍断，都只能返回 false 或完整值，不能给半截。
    struct CutCase {
        std::wstring json;
        size_t cut{};
        std::string Describe() const { return "截断到 " + std::to_string(cut) + " 字符"; }
    };
    const std::wstring full = L"{\"type\":\"video\",\"title\":\"Cyberpunk Rain\",\"file\":\"final.mp4\"}";
    suite.ForAll<CutCase>("I8b 任意位置截断都不产生半截字段值", 2000, 0xEF4051,
        [&](prop::Rng& rng) { return CutCase{full, static_cast<size_t>(rng.Range(0, static_cast<int>(full.size())))}; },
        [](const CutCase& c) -> std::string {
            std::wstring value;
            const bool found = JsonTopLevelString(c.json.substr(0, c.cut), L"title", value);
            if (!found && !value.empty()) return "解析失败却留下了半截值";
            // 成功时值必须是完整标题或空（截在 key 之前时根本不会找到）。
            if (found && !value.empty() && value != L"Cyberpunk Rain")
                return "成功时取到的不是完整标题";
            return {};
        });
}

} // namespace

int main() {
    prop::Suite suite;
    PauseReasonsAreIndependent(suite);
    CropIsAlwaysWellFormed(suite);
    SavedWallpaperRoundTrips(suite);
    WorkerWNeverLeaks(suite);
    WorkshopJsonReadsTopLevelOnly(suite);
    WallpaperSwitchKeepsExternalReasons(suite);
    CropNeedsExplicitValidFlag(suite);
    JsonFailureLeavesNoPartialValue(suite);
    return suite.Report() ? 0 : 1;
}
