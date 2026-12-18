# Shared game-wrapper wire

Vendor-agnostic helpers every shim links:

| File | Role |
|------|------|
| `gw_udp_emit.*` | Build `GW01` frames (DeviceGrid / AmbxAux / **SemanticCue type 4**) and push via SDK pkt 12; `PushEndSession` → pkt 13 (name is historical; keep in sync with `GameLightingFormat.h`) |
| `gw_sdk_client.*` | OpenRGB SDK `:6742` connect / push / poll / EndSession |
| `gw_capture_log.*` | Optional session capture under `%TEMP%` |
| `gw_source_name.*` | 24-byte GW01 `source` tag from host exe (`logi:` / `lfx:` / bare); hash-truncates long names |
| `gw_session_catalog.txt` | exe → vendor/helpers for the session supervisor |
| `gw_session_watch/` | Cross-vendor process supervisor (helpers + exclusive session + clear) |
| `install_gw_session_watch.ps1` | Install/uninstall HKCU Run for `gw_session_watch` |

Do **not** put Razer / Logitech / iCUE / amBX SDK types here — those belong in `../razer/`, `../logitech/`, etc.

## Session supervisor

DLL shims stay **pre-installed** beside games (`LoadLibrary` needs them at process start). `gw_session_watch` listens for catalogued Chroma/amBX exes and:

1. On game start — start only that vendor’s helpers (e.g. amBX soft desktop/meter); kill soft when a Chroma title is active.
2. On game end — kill `ambx_soft_capture`, send SDK **pkt 13** EndSession so Spatial drops the GW01 snapshot.

```powershell
cmake -S tools/game_wrappers/common/gw_session_watch -B tools/game_wrappers/common/gw_session_watch/build -A x64
cmake --build tools/game_wrappers/common/gw_session_watch/build --config Release
.\tools\game_wrappers\common\install_gw_session_watch.ps1
```

Log: `%TEMP%\openrgb_gw_session_watch.log`. Catalog: `%LOCALAPPDATA%\OpenRGB\game_wrappers\gw_session_catalog.txt` (edit to add titles).
