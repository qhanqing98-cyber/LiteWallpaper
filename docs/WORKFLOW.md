# 开发流程

写给"和 AI 一起改这个仓库"的人（包括 AI 自己）。目标只有一个：**只接受可验证的改动**。
铁律在根 `AGENTS.md` 的「验证回路」一节，这里是怎么落地。

## 0. 一条命令

```powershell
powershell -ExecutionPolicy Bypass -File scripts\check.ps1
```

顺序：结束占用进程 → `build.ps1`（CMake + MSVC + ctest）→ `git diff --check` → 冒烟（14 秒）。
退出码 `0` 全绿、`1` 构建或单测失败、`2` diff 检查失败、`3` 冒烟失败。失败时只打印日志尾部，全绿时安静。

## 1. 三种任务模板

### A. 小修（改一行、修一个崩溃、调一段逻辑）

| 阶段 | 谁做 | 产出 |
|---|---|---|
| 描述 | 所有者 | 症状 + 期望行为，越具体越好（"切到 scene 壁纸后 30 秒内退出，托盘图标还在"） |
| 改动清单 | AI | 改哪几个文件、每个为什么、怎么验证 —— **等所有者点头再动手** |
| 实现 | AI | 一次一个假设，不跨模块 |
| 过门 | AI | `scripts\check.ps1`，贴退出码与关键日志行 |
| 复查 | 所有者 | `git diff` 看一遍（AI 不许自己 commit） |

### B. 新功能

| 阶段 | 谁做 | 产出 |
|---|---|---|
| 需求 | 所有者 | 一句话需求 + **用户视角的验收标准**（能演示的行为） |
| 验收清单 | AI | 打算加的测试/冒烟断言，先给所有者砍 |
| 实现 | AI | 功能 + 至少一个能自动跑的用例 |
| 过门 | AI | `check.ps1` + 需要看画面时给 `scripts\capture_ui.py` 的截图 |
| 手验 | 所有者 | 自己开机看一眼（AI 看不到屏幕，也感觉不到卡） |

**没有自动用例的新功能不算完成。** 否则下次改动会悄悄退化，而且没人知道。

### C. 排查（"有时候就没了"）

| 阶段 | 谁做 | 产出 |
|---|---|---|
| 症状 | 所有者 | 时间、当时在干什么、有没有托盘图标残留 |
| 加观测 | AI | **先只加日志/埋点，不改逻辑** —— 见 `src/diag.h` |
| 复现 | 所有者 | 跑一次，把 `engine.log` 的相关行发回来 |
| 定性 | AI | 读日志给结论：`STOP` = 干净退出 / `CRASH` = 访问违例 / `TERMINATE` = 未捕获异常 / 什么都没有 = 真静默 |
| 修 | AI | 针对确证原因改，改完加一条回归用例或一条 `PITFALLS` |

**症状说不清时先上观测，不要靠猜着改五处。**（2026-11-29 那次就是这样定的性。）

## 2. 改动清单模板（AI 动手前必须给）

```markdown
### 改动清单
- 症状：<一句话>
- 根因假设：<我为什么认为原因在这里，用了什么证据>
- 要改：src/player.cpp（渲染线程加 try/catch）、src/diag.h（新增 CRASH 记录）
- 不改：settings.cpp（与症状无关，避免扩大风险）
- 验证：scripts\check.ps1 全绿 + --preview --smoke-test 帧数 > 5
- 风险：<最坏情况是什么，怎么退>
```

所有者只需要审这一张清单，比事后 review 300 行 diff 便宜得多。

## 3. 验收清单模板（贴进 `docs/TESTING.md` 的新小节）

```markdown
## <日期> <这次改了什么>

- 构建：`scripts\check.ps1` 退出码 0
- 单测：policy_and_crop / workshop_parse 全绿
- 行为证据：`engine.log` 里 <贴关键行：PLAY / PAUSE / METRIC frames= / CRASH / TERMINATE>
- 数字：冒烟 <N> 帧（14 秒），`measure.ps1` 采样 cpu_mean=<x>% private_peak=<y> MB
- 没验证：<明确列出，例："未做实机 30 分钟连续播放；未在 125% DPI 下复测">
```

最后一行最重要：**没验证的要写出来，不要把推断写成事实。**

## 4. 工具速查

| 要什么 | 用什么 |
|---|---|
| 构建 + 单测 + 冒烟一条龙 | `scripts\check.ps1` |
| 只构建 | `scripts\build.ps1`（Debug/Release） |
| 单测单独跑 | `ctest --test-dir build -C Release --output-on-failure` |
| 冒烟（渲染/暂停/恢复） | `build\Release\LiteWallpaper.exe --video <mp4> --preview --smoke-test` |
| 看界面长什么样 | `python scripts\capture_ui.py out.png`（AI 靠这个"看"） |
| 量化占用 | `scripts\measure.ps1 -Video <mp4> -Seconds 900 -Preview` → `build\measurement.csv` |
| 运行时日志 | `%LOCALAPPDATA%\LiteWallpaper\engine.log` |
| 崩溃/异常 | 同上，找 `CRASH code=0x…` / `TERMINATE …` 行 |

## 5. 提交纪律

- **AI 不执行 `git commit` / `git push`**，只告知"可以提交了"。
- 一次改动一次提交；提交前 `git diff --check` 干净。
- 大改动、跨模块改动：先提交当前状态或开分支，确保能整段 `git revert`。
- 提交信息一行说清"改了什么、为什么"：`player: 渲染线程兜住异常，避免静默退出`。

## 6. 禁止清单

- 在没跑过构建的代码上说"已完成"。
- 一次改动跨三个以上模块。
- 顺手"优化"没有测试覆盖的核心逻辑（`player.cpp` 的渲染时序、`desktop.cpp` 的 WorkerW 挂载）。
- 改 `build/`、`thirdparty/`、`web/webwallgl.global.min.js` 这些生成或拉取的产物。
- 用"应该没问题""理论上可以"代替验证。

## 7. 踩坑沉淀（`docs/PITFALLS.md` 的一条格式）

```markdown
## N. 一句话症状

**现象**：用户能看到的样子。
**原因**：真正的根因（不是"某处有 bug"）。
**解法**：改了什么。
**怎么验证**：一条能重复执行的检查（命令、日志行、窗口数量对比）。
```

有"怎么验证"这一条，这个坑才真正被填上；没有的话，半年后还会踩第二次。

## 8. 已知陷阱（血泪）

- **`--smoke-test` 必须配 `--preview`**：屏幕上只要有最大化窗口（连聊天窗口都算），`PrimaryCovered()`
  判定为遮挡 → 自动暂停 → 帧数 0 → 冒烟失败。这不是 bug，是设计内的行为。
- **构建前必须结束正在运行的实例**，否则 `LNK1104: 无法打开文件 LiteWallpaper.exe`。`check.ps1` 已代做。
- **AI 没有眼睛也没有秤**：UI 改动给截图、性能改动给 `measure.ps1` 的数字，否则它只能"猜着说好"。
- **`engine.log` 是唯一的现场**：进程被打断时没有别的机会留痕，任何"静默退出"都必须先证明日志里有没有 `STOP` 行。
