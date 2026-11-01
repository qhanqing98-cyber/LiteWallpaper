// 创意工坊解析的单元测试：project.json 顶层字段、libraryfolders.vdf 路径。
#include "workshop_parse.h"
#include <cstdio>
#include <string>

namespace {
int failures = 0;

void Expect(bool condition, const char* name) {
    if (condition) {
        std::printf("ok   %s\n", name);
    } else {
        std::printf("FAIL %s\n", name);
        ++failures;
    }
}
} // namespace

int main() {
    // 真实 project.json 的结构：嵌套的 general.properties.schemecolor.type 也是 "type"，
    // 必须只取顶层的那个（回归用例）。
    const std::wstring project = LR"({
	"contentrating" : "Everyone",
	"file" : "final.mp4",
	"general" :
	{
		"properties" :
		{
			"schemecolor" :
			{
				"type" : "color",
				"value" : "0.19 0.11 0.11"
			}
		}
	},
	"preview" : "preview.jpg",
	"title" : "Cyberpunk Rain 1080p 60fps 无缝",
	"type" : "video"
})";
    std::wstring value;
    Expect(JsonTopLevelString(project, L"type", value) && value == L"video", "json: top-level type wins over nested");
    Expect(JsonTopLevelString(project, L"title", value) && value == L"Cyberpunk Rain 1080p 60fps 无缝", "json: non-ascii title");
    Expect(JsonTopLevelString(project, L"file", value) && value == L"final.mp4", "json: file");
    Expect(!JsonTopLevelString(project, L"missing", value), "json: missing key");

    const std::wstring escaped = LR"({"type":"video","title":"艾莲 \"鲨鱼妹\""})";
    Expect(JsonTopLevelString(escaped, L"title", value) && value == L"艾莲 \"鲨鱼妹\"", "json: escaped quotes");
    Expect(JsonTopLevelString(escaped, L"type", value) && value == L"video", "json: compact form");

    const std::wstring scene = LR"({"type":"scene","file":"scene.json"})";
    Expect(JsonTopLevelString(scene, L"type", value) && value == L"scene", "json: scene type");

    const std::wstring vdf = LR"("libraryfolders"
{
	"0"
	{
		"path"		"C:\\Program Files (x86)\\Steam"
	}
	"1"
	{
		"path"		"D:\\SteamLibrary"
	}
})";
    const std::vector<std::wstring> paths = VdfLibraryPaths(vdf);
    Expect(paths.size() == 2, "vdf: two libraries");
    Expect(paths.size() == 2 && paths[0] == L"C:\\Program Files (x86)\\Steam", "vdf: unescape first path");
    Expect(paths.size() == 2 && paths[1] == L"D:\\SteamLibrary", "vdf: second path");

    std::printf(failures ? "FAILED %d\n" : "PASSED\n", failures);
    return failures ? 1 : 0;
}
