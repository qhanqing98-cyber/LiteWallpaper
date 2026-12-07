#pragma once
// 宽字符 ↔ UTF-8。中文路径是常态，转换只在写日志、写配置文件、解析 UTF-8 文本时发生。
// 单独成文件是因为原先 main.cpp 与 diag.h 各有一份实现，行为还不一致：diag 那份在
// 非法 UTF-8 上返回空串，main 那份返回乱码。合并后只有一个实现。
#include <windows.h>
#include <string>

namespace text {

inline std::string Utf8(const std::wstring& input) {
    if (input.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), n,
                        nullptr, nullptr);
    return out;
}

// 非法 UTF-8 返回空串而不是乱码：调用方据此走"没记住壁纸"的分支，比拿一个坏路径
// 去 LoadVideo 更好（后者会弹一个看不懂的解码失败）。
inline std::wstring FromUtf8(const std::string& input) {
    if (input.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                                      static_cast<int>(input.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()),
                        out.data(), n);
    return out;
}

} // namespace text
