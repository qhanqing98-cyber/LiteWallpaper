#pragma once
#include <string>
#include <vector>

// 创意工坊里的三类壁纸：video 可以直接播放，scene / web 要交给 Wallpaper Engine 渲染。
enum class WorkshopKind { Video, Scene, Web };

struct WorkshopItem {
    std::wstring title;   // project.json 的 title，缺失时用工坊 ID
    std::wstring detail;  // 展示用次要信息（类型 + 创意工坊 ID）
    std::wstring video;   // video 类型：mp4 全路径
    std::wstring project; // scene / web：project.json 全路径（交给 WE）
    std::wstring preview; // 预览图全路径，可能为空
    WorkshopKind kind{WorkshopKind::Video};
};

// 扫描 Wallpaper Engine 创意工坊（appid 431960），按 类型 → 标题 排序。
std::vector<WorkshopItem> LoadWorkshopVideos(std::wstring* root = nullptr);

// 在 Steam 库目录里找 wallpaper_engine\wallpaper64.exe，找不到返回空串。
std::wstring FindWallpaperEngine();

// Steam 客户端是否在后台运行（WE 的渲染器需要它）。
bool SteamRunning();

// 用 WE 渲染指定 project.json（scene / web 壁纸的唯一可行方案）。
bool LaunchWallpaperEngine(const std::wstring& engineExe, const std::wstring& projectJson);
