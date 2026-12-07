#pragma once
#include <cstdlib>
#include <string>
#include <vector>

// 只在 JSON 的**顶层对象**里取一个字符串字段。
// 注意：project.json 里 "type" 会出现多次（general.properties.*.type = "color"），
// 所以不能简单地找第一个匹配，必须按层级走。
inline bool JsonTopLevelString(const std::wstring& json, const wchar_t* key, std::wstring& value) {
    const size_t size = json.size();
    size_t pos = 0;

    auto skipSpace = [&]() {
        while (pos < size && (json[pos] == L' ' || json[pos] == L'\t' || json[pos] == L'\r' || json[pos] == L'\n')) ++pos;
    };

    auto readString = [&](std::wstring& out) -> bool {
        if (pos >= size || json[pos] != L'"') return false;
        ++pos;
        out.clear();
        while (pos < size) {
            const wchar_t c = json[pos++];
            if (c == L'\\' && pos < size) {
                const wchar_t escaped = json[pos++];
                switch (escaped) {
                case L'n': out.push_back(L'\n'); break;
                case L'r': out.push_back(L'\r'); break;
                case L't': out.push_back(L'\t'); break;
                case L'u':
                    if (pos + 4 <= size) {
                        const std::wstring hex = json.substr(pos, 4);
                        wchar_t* end{};
                        const unsigned long code = wcstoul(hex.c_str(), &end, 16);
                        if (end && *end == L'\0') out.push_back(static_cast<wchar_t>(code));
                        pos += 4;
                    }
                    break;
                default: out.push_back(escaped); break;
                }
            } else if (c == L'"') {
                return true;
            } else {
                out.push_back(c);
            }
        }
        // 未闭合的字符串：不能把已经读到的半截内容留给调用方。原实现直接 return false，
        // 而 workshop.cpp 有几处忽略了返回值，于是"Cyberpunk"（原文 "Cyberpunk\nRain"）
        // 这样的半截标题会被当成有效值显示出来（INVARIANTS C9）。
        out.clear();
        return false;
    };

    // 跳过一个值：字符串、对象、数组或字面量（数字 / true / false / null）。
    auto skipValue = [&]() -> bool {
        skipSpace();
        if (pos >= size) return false;
        const wchar_t c = json[pos];
        if (c == L'"') {
            std::wstring ignored;
            return readString(ignored);
        }
        if (c == L'{' || c == L'[') {
            int depth = 0;
            while (pos < size) {
                const wchar_t ch = json[pos];
                if (ch == L'"') {
                    std::wstring ignored;
                    if (!readString(ignored)) return false;
                    continue;
                }
                if (ch == L'{' || ch == L'[') {
                    ++depth;
                    ++pos;
                    continue;
                }
                if (ch == L'}' || ch == L']') {
                    ++pos;
                    if (--depth == 0) return true;
                    continue;
                }
                ++pos;
            }
            return false;
        }
        while (pos < size && json[pos] != L',' && json[pos] != L'}' && json[pos] != L']') ++pos;
        return true;
    };

    skipSpace();
    if (pos >= size || json[pos] != L'{') return false;
    ++pos;

    while (true) {
        skipSpace();
        if (pos >= size || json[pos] == L'}') return false;

        std::wstring name;
        if (!readString(name)) return false;
        skipSpace();
        if (pos >= size || json[pos] != L':') return false;
        ++pos;
        skipSpace();

        if (name == key) return readString(value);
        if (!skipValue()) return false;

        skipSpace();
        if (pos < size && json[pos] == L',') {
            ++pos;
            continue;
        }
        return false;
    }
}

// libraryfolders.vdf 里所有 "path" "D:\\SteamLibrary"（还原 VDF 的 \\ 转义）。
inline std::vector<std::wstring> VdfLibraryPaths(const std::wstring& vdf) {
    std::vector<std::wstring> paths;
    const std::wstring key = L"\"path\"";
    size_t pos = 0;
    while ((pos = vdf.find(key, pos)) != std::wstring::npos) {
        const size_t open = vdf.find(L'"', pos + key.size());
        if (open == std::wstring::npos) break;
        const size_t close = vdf.find(L'"', open + 1);
        if (close == std::wstring::npos) break;

        const std::wstring raw = vdf.substr(open + 1, close - open - 1);
        std::wstring path;
        path.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == L'\\' && i + 1 < raw.size() && raw[i + 1] == L'\\') {
                path.push_back(L'\\');
                ++i;
            } else {
                path.push_back(raw[i]);
            }
        }
        if (!path.empty()) paths.push_back(std::move(path));
        pos = close + 1;
    }
    return paths;
}
