# Errors

## 2026-10-12 — Build prerequisites
- Existing Visual Studio Build Tools installation had no MSVC component; MinGW was 32-bit legacy and unsuitable for the selected Windows SDK/WRL implementation.
- Silent VS Installer modification exited with 5007: must launch elevated. Shell escalation alone does not elevate the Windows token. Retried with the standard Windows RunAs elevation flow.
- WMI hardware queries were denied; do not report an inferred GPU or verified hardware decode.

## 2026-10-13 — UI verification
- Windows `LONG` and C++ `int` require an explicit conversion when used together in `std::max`; fixed the two layout expressions and rebuilt.
- Launching an interactive app with `STARTUPINFO.wShowWindow=SW_HIDE` can override its first `ShowWindow` call. Explicit UI/wallpaper display now checks visibility and repeats the requested show if necessary.
- The native automation helper could observe an owned file dialog but could not reliably address its edit control through the owner window. Verified opening/cancellation, and use command-line-generated local videos for playback verification.
