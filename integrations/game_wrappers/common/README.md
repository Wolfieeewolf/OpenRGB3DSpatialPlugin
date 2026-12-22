# Shared game-wrapper wire

Vendor-agnostic helpers every shim links:

| File | Role |
|------|------|
| `gw_udp_emit.*` | Build `GW01` frames (DeviceGrid / AmbxAux / **SemanticCue type 4**) and push via SDK pkt 12; `PushEndSession` → pkt 13 (name is historical; keep in sync with `GameLightingFormat.h`) |
| `gw_sdk_client.*` | OpenRGB SDK `:6742` connect / push / poll / EndSession |
| `gw_capture_log.*`, `dev_log.cmake` | Log for the dev copy only |
| `gw_source_name.*` | 24-byte GW01 `source` tag from host exe (`logi:` / `lfx:` / bare); hash-truncates long names |
| `gw_session_catalog.txt` | Exe names of the games the plugin watches |

Do **not** put Razer / Logitech / iCUE / amBX SDK types here — those belong in `../razer/`, `../logitech/`, etc.

## Session end

While **Game wrapper capture** is loaded, `GameWrapperSessionMonitor` looks twice a second for the
games in `gw_session_catalog.txt` (built into the plugin) and clears the room when one exits or
crashes. To use your own list, put a copy in `%LOCALAPPDATA%\OpenRGB\game_wrappers\`: one exe
name per line.

## Dev copy and shipped copy

- **Shipped** (`build_shims.ps1`, CI, a plain `cmake`): no log code, no debug switches, no symbols.
- **Dev** (`build_shims.ps1 -Dev` → `out-dev/`, or `-DGW_DEV_LOG=ON`): writes
  `%TEMP%\openrgb_gw_capture_<exe>_<pid>.log` (newest also `openrgb_gw_capture_latest.log`) and reads the
  `OPENRGB_*` debug variables. `OPENRGB_GW_CAPTURE` = `full` / `sampled` (~10 Hz) / `0`.

Log only through `GW_CAPTURE(...)`, `GW_LOG(...)`, `GW_LOG_ALWAYS(...)`, read debug variables with `GW_DEV_ENV(...)`, and
put code that only feeds the log inside `#ifdef GW_DEV_LOG`.
