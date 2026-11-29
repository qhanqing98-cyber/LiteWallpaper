# web/AGENTS.md

## 规矩

- `webwallgl.global.min.js` 是 `scripts\fetch-deps.ps1` 拉来的第三方产物（约 1 MB），**不要手改、不要提交**；
  要升级就改 `fetch-deps.ps1` 里的来源与版本。
- `player.html` 是宿主页面：用 `chrome.webview.postMessage` 回传 `boot` / `ready` / `tick` / `error`，
  用 `message` 事件接收 `pause` / `resume` / `pointer` / `leave`。改协议必须同步改 `src/webhost.cpp`，
  两边字段名与语义一起改。
- 保留 `tick` 里的 `frames` 计数：它是唯一能证明"真的在渲染"的信号（被遮挡时帧数会停住，但界面看着正常）。
- 页面走虚拟主机加载（`https://app.local/…`、`https://wallpaper.local/…`），不要改成 `file://`。
- 调试时不要加 `--headless`：无头模式下 `requestAnimationFrame` 本来就不跑，会误判成渲染失败。
- 桌面壁纸不做音频：保持 `setAudio(null)`，不要加音频可视化。
