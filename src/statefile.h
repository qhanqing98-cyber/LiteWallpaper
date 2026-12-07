#pragma once
// 上次使用的壁纸：video.txt 的行格式。
// 新格式是三行 kind=/path=/title=；旧格式（整个文件只有一行视频路径）必须继续能读。
// 纯字符串进、纯字符串出，不碰文件系统，所以畸形输入可以随便喂——历史事故
// （00a96b2 引入新格式）正是"格式变了但旧文件还在"。
#include "text.h"
#include <string>

struct SavedWallpaper {
    std::wstring kind, path, title;
    bool legacy{}; // true = 旧格式，path 直接就是视频全路径
    bool scene() const { return kind == L"scene" || kind == L"web"; }
};

// 容忍 CRLF、缺字段、重复字段（后者覆盖前者）、超长行、非法 UTF-8（该字段退化成空）。
inline SavedWallpaper ParseSavedWallpaper(const std::string& bytes) {
    SavedWallpaper saved;
    if (bytes.rfind("kind=", 0) != 0) { // 旧格式：整个文件就是一行视频路径
        saved.legacy = true;
        saved.path = text::FromUtf8(bytes);
        while (!saved.path.empty() && (saved.path.back() == L'\n' || saved.path.back() == L'\r'))
            saved.path.pop_back();
        return saved;
    }
    size_t pos = 0;
    while (pos <= bytes.size()) {
        const size_t end = bytes.find('\n', pos);
        std::string line = bytes.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("kind=", 0) == 0) saved.kind = text::FromUtf8(line.substr(5));
        else if (line.rfind("path=", 0) == 0) saved.path = text::FromUtf8(line.substr(5));
        else if (line.rfind("title=", 0) == 0) saved.title = text::FromUtf8(line.substr(6));
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return saved;
}

// 写回时的序列化：kind 只认 video/scene/web，其余按 video 处理，避免写出半截状态。
inline std::string FormatSavedWallpaper(const std::wstring& kind, const std::wstring& path,
                                        const std::wstring& title) {
    if (kind == L"scene" || kind == L"web")
        return "kind=" + text::Utf8(kind) + "\npath=" + text::Utf8(path) + "\ntitle=" +
               text::Utf8(title) + "\n";
    return "kind=video\npath=" + text::Utf8(path) + "\n";
}
