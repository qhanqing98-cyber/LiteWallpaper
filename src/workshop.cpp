#include "workshop.h"
#include "workshop_parse.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace fs = std::filesystem;
namespace {
constexpr const wchar_t* kAppId = L"431960"; // Wallpaper Engine

std::wstring SteamRoot() {
    wchar_t buffer[1024]{};
    DWORD size = sizeof(buffer);
    const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath",
                                        RRF_RT_REG_SZ | RRF_NOEXPAND, nullptr, buffer, &size);
    return status == ERROR_SUCCESS ? std::wstring(buffer) : std::wstring();
}

std::wstring ReadUtf8File(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3); // UTF-8 BOM
    }
    if (bytes.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring text(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), length);
    return text;
}

// Steam 本体 + libraryfolders.vdf 里登记的其它库。
std::vector<std::wstring> SteamLibraries() {
    std::vector<std::wstring> libraries;
    const std::wstring steam = SteamRoot();
    if (steam.empty()) return libraries;

    libraries.push_back(steam);
    for (const auto& path : VdfLibraryPaths(ReadUtf8File(fs::path(steam) / L"steamapps" / L"libraryfolders.vdf")))
        libraries.push_back(path);
    return libraries;
}

bool IsVideoExtension(const fs::path& file) {
    std::wstring extension = file.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return extension == L".mp4" || extension == L".webm" || extension == L".mkv" || extension == L".mov";
}

fs::path FindVideo(const fs::path& dir, const std::wstring& declared) {
    std::error_code ec;
    if (!declared.empty()) {
        const fs::path candidate = dir / declared;
        if (fs::is_regular_file(candidate, ec)) return candidate;
    }
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && IsVideoExtension(entry.path())) return entry.path();
    }
    return {};
}

fs::path FindPreview(const fs::path& dir, const std::wstring& declared) {
    std::error_code ec;
    if (!declared.empty()) {
        const fs::path candidate = dir / declared;
        if (fs::is_regular_file(candidate, ec)) return candidate;
    }
    for (const wchar_t* name : {L"preview.jpg", L"preview.png", L"preview.gif", L"preview.jpeg"}) {
        const fs::path candidate = dir / name;
        if (fs::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

std::wstring KindLabel(WorkshopKind kind) {
    switch (kind) {
    case WorkshopKind::Video: return L"视频";
    case WorkshopKind::Scene: return L"场景 · 需 Wallpaper Engine";
    case WorkshopKind::Web: return L"网页 · 需 Wallpaper Engine";
    }
    return L"未知";
}

int KindOrder(WorkshopKind kind) {
    switch (kind) {
    case WorkshopKind::Video: return 0;
    case WorkshopKind::Web: return 1;
    case WorkshopKind::Scene: return 2;
    }
    return 3;
}
} // namespace

std::vector<WorkshopItem> LoadWorkshopVideos(std::wstring* root) {
    std::vector<WorkshopItem> items;
    for (const auto& library : SteamLibraries()) {
        const fs::path base = fs::path(library) / L"steamapps" / L"workshop" / L"content" / kAppId;
        std::error_code ec;
        if (!fs::is_directory(base, ec)) continue;
        if (root && root->empty()) *root = base.wstring();

        for (const auto& entry : fs::directory_iterator(base, ec)) {
            if (!entry.is_directory()) continue;
            const fs::path dir = entry.path();
            const fs::path project = dir / L"project.json";
            if (!fs::is_regular_file(project, ec)) continue;

            const std::wstring json = ReadUtf8File(project);
            std::wstring type;
            if (!JsonTopLevelString(json, L"type", type)) continue;

            WorkshopKind kind;
            if (_wcsicmp(type.c_str(), L"video") == 0) kind = WorkshopKind::Video;
            else if (_wcsicmp(type.c_str(), L"scene") == 0) kind = WorkshopKind::Scene;
            else if (_wcsicmp(type.c_str(), L"web") == 0) kind = WorkshopKind::Web;
            else continue; // application 等类型跳过

            std::wstring title, file, preview;
            JsonTopLevelString(json, L"title", title);
            JsonTopLevelString(json, L"file", file);
            JsonTopLevelString(json, L"preview", preview);

            WorkshopItem item;
            item.kind = kind;
            item.title = title.empty() ? dir.filename().wstring() : title;
            item.detail = KindLabel(kind) + L" · 创意工坊 " + dir.filename().wstring();
            item.preview = FindPreview(dir, preview).wstring();

            if (kind == WorkshopKind::Video) {
                const fs::path video = FindVideo(dir, file);
                if (video.empty()) continue; // 没有可播文件就没有意义
                item.video = video.wstring();
            } else {
                // scene / web 交给 WE：它自己会去解析 scene.pkg / index.html。
                item.project = project.wstring();
            }
            items.push_back(std::move(item));
        }
    }

    std::sort(items.begin(), items.end(), [](const WorkshopItem& a, const WorkshopItem& b) {
        if (a.kind != b.kind) return KindOrder(a.kind) < KindOrder(b.kind);
        return _wcsicmp(a.title.c_str(), b.title.c_str()) < 0;
    });
    return items;
}

std::wstring FindWallpaperEngine() {
    std::error_code ec;
    for (const auto& library : SteamLibraries()) {
        const fs::path base = fs::path(library) / L"steamapps" / L"common" / L"wallpaper_engine";
        const fs::path exe = base / L"wallpaper64.exe";
        if (fs::is_regular_file(exe, ec)) return exe.wstring();
        const fs::path exe32 = base / L"wallpaper32.exe";
        if (fs::is_regular_file(exe32, ec)) return exe32.wstring();
    }
    return {};
}

bool SteamRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"steam.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

bool LaunchWallpaperEngine(const std::wstring& engineExe, const std::wstring& projectJson) {
    if (engineExe.empty() || projectJson.empty()) return false;
    std::wstring command = L"\"" + engineExe + L"\" -control openWallpaper -file \"" + projectJson + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                                        &startup, &process);
    if (!started) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
