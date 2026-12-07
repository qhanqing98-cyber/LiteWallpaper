#pragma once
// 极小的属性测试骨架：随机生成输入 → 断言性质 → 失败时收缩到最小反例。
// 不引第三方库（AGENTS.md：不新增运行时依赖）。每个性质用固定种子，跑起来可复现。
//
// 用法：反例类型自己实现 std::string Describe() const 用来打印；没实现的打印类型名。
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace prop {

namespace detail {
template <typename T>
auto DescribeImpl(const T& c, int) -> decltype(c.Describe()) {
    return c.Describe();
}
template <typename T>
std::string DescribeImpl(const T&, long) {
    return "<case>";
}
} // namespace detail

template <typename T>
std::string Describe(const T& c) {
    return detail::DescribeImpl(c, 0);
}

// xorshift64*：确定性、可复现，不依赖 <random> 的实现细节。
class Rng {
public:
    explicit Rng(uint64_t seed) : state_(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t Next() {
        state_ ^= state_ >> 12;
        state_ ^= state_ << 25;
        state_ ^= state_ >> 27;
        return state_ * 0x2545F4914F6CDD1Dull;
    }
    uint32_t U32() { return static_cast<uint32_t>(Next() >> 32); }
    // [lo, hi] 闭区间；hi <= lo 时返回 lo。
    int Range(int lo, int hi) {
        if (hi <= lo) return lo;
        return lo + static_cast<int>(U32() % static_cast<uint32_t>(hi - lo + 1));
    }
    bool Flag(int percent = 50) { return Range(1, 100) <= percent; }
    double Real(double lo, double hi) {
        const double unit = static_cast<double>(U32()) / 4294967296.0;
        return lo + unit * (hi - lo);
    }
    // 故意包含边界值：0、-0、负数、NaN、inf、极值都按概率出现，专抓没做守卫的代码。
    double HostileReal(double lo, double hi) {
        switch (Range(0, 19)) {
        case 0: return 0.0;
        case 1: return -0.0;
        case 2: return -1.0;
        case 3: return std::numeric_limits<double>::infinity();
        case 4: return -std::numeric_limits<double>::infinity();
        case 5: return std::numeric_limits<double>::quiet_NaN();
        case 6: return 1e308;
        case 7: return 1e-308;
        default: return Real(lo, hi);
        }
    }
    // 随机宽字符串：ASCII、中文、引号、反斜杠、换行、控制字符都会出现。
    std::wstring Text(size_t maxLen, bool allowNewline = true) {
        const size_t length = static_cast<size_t>(Range(0, static_cast<int>(maxLen)));
        std::wstring out;
        out.reserve(length);
        for (size_t i = 0; i < length; ++i) {
            switch (Range(0, 11)) {
            case 0: out.push_back(L'"'); break;
            case 1: out.push_back(L'\\'); break;
            case 2: out.push_back(allowNewline ? L'\n' : L' '); break;
            case 3: out.push_back(allowNewline ? L'\r' : L' '); break;
            case 4: out.push_back(static_cast<wchar_t>(Range(1, 31))); break; // 控制字符
            case 5: out.push_back(L'壁'); break;
            case 6: out.push_back(L'测'); break;
            case 7: out.push_back(static_cast<wchar_t>(0x4E00 + Range(0, 0x51FF))); break;
            default: out.push_back(static_cast<wchar_t>(Range(32, 126))); break;
            }
        }
        return out;
    }
    std::string Bytes(size_t maxLen) {
        const size_t length = static_cast<size_t>(Range(0, static_cast<int>(maxLen)));
        std::string out;
        out.reserve(length);
        for (size_t i = 0; i < length; ++i) out.push_back(static_cast<char>(Range(0, 255)));
        return out;
    }

private:
    uint64_t state_;
};

struct Failure {
    std::string property;
    std::string counterexample;
    std::string detail;
};

class Suite {
public:
    // holds(c) 返回空串表示性质成立，否则返回失败原因。
    // shrink(rng, c) 返回更小的候选，用来把反例收缩到最小；不提供则不收缩。
    template <typename Case, typename Gen, typename Holds, typename Shrink>
    void ForAll(const char* name, int iterations, uint64_t seed, Gen gen, Holds holds, Shrink shrink) {
        Rng rng(seed);
        for (int i = 0; i < iterations; ++i) {
            Case c = gen(rng);
            std::string why = holds(c);
            if (why.empty()) continue;
            Case best = c;
            std::string bestWhy = why;
            for (int round = 0; round < 64; ++round) {
                bool improved = false;
                for (Case smaller : shrink(rng, best)) {
                    std::string w = holds(smaller);
                    if (!w.empty() && Describe(smaller).size() < Describe(best).size()) {
                        best = smaller;
                        bestWhy = w;
                        improved = true;
                        break;
                    }
                }
                if (!improved) break;
            }
            failures_.push_back({name, Describe(best), bestWhy});
            return; // 每个性质只报第一个反例，报告里更好读
        }
        ++passed_;
    }

    template <typename Case, typename Gen, typename Holds>
    void ForAll(const char* name, int iterations, uint64_t seed, Gen gen, Holds holds) {
        ForAll<Case>(name, iterations, seed, gen, holds, [](Rng&, const Case&) { return std::vector<Case>{}; });
    }

    // 手写的定值用例（回归用例）：同一个断言接口，报告格式一致。
    template <typename Case, typename Holds>
    void Example(const char* name, const Case& c, Holds holds) {
        std::string why = holds(c);
        if (!why.empty()) failures_.push_back({name, Describe(c), why});
        else ++passed_;
    }

    bool Report() const {
        for (const auto& f : failures_) {
            std::printf("FAIL %s\n", f.property.c_str());
            std::printf("     counterexample: %s\n", f.counterexample.c_str());
            std::printf("     reason: %s\n", f.detail.c_str());
        }
        std::printf("%s  %zu properties passed, %zu counterexamples\n", failures_.empty() ? "PASS" : "FAILED",
                    passed_, failures_.size());
        return failures_.empty();
    }
    size_t Failures() const { return failures_.size(); }

private:
    std::vector<Failure> failures_;
    size_t passed_{};
};

} // namespace prop
