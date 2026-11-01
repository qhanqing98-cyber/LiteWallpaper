#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "workshop.h"

// 模态列出创意工坊壁纸；用户确认返回 true，并把选中条目写入 selected。
bool ShowWorkshopLibrary(HWND owner, const std::vector<WorkshopItem>& items, WorkshopItem& selected);
