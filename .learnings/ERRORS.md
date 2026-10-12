# Errors

## 2026-10-12 — Build prerequisites
- Existing Visual Studio Build Tools installation had no MSVC component; MinGW was 32-bit legacy and unsuitable for the selected Windows SDK/WRL implementation.
- Silent VS Installer modification exited with 5007: must launch elevated. Shell escalation alone does not elevate the Windows token. Retried with the standard Windows RunAs elevation flow.
- WMI hardware queries were denied; do not report an inferred GPU or verified hardware decode.
