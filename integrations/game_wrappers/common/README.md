# Shared game-wrapper wire

Vendor-agnostic helpers every shim links:

| File | Role |
|------|------|
| `gw_udp_emit.*` | Build `GW01` frames (DeviceGrid / AmbxAux / **SemanticCue type 4**) and push via SDK pkt 12; `PushEndSession` → pkt 13 (name is historical; keep in sync with `GameLightingFormat.h`) |
| `gw_sdk_client.*` | OpenRGB SDK `:6742` connect / push / poll / EndSession |
| `gw_capture_log.*` | Optional session capture under `%TEMP%` |
| `gw_source_name.*` | 24-byte GW01 `source` tag from host exe (`logi:` / `lfx:` / bare); hash-truncates long names |
| `gw_session_catalog.txt` | exe → vendor, used by the in-plugin session monitor |

Do **not** put Razer / Logitech / iCUE / amBX SDK types here — those belong in `../razer/`, `../logitech/`, etc.

## Session end

OpenRGB with **Game wrapper capture** loaded runs `GameWrapperSessionMonitor` (Toolhelp + catalog → `ClearSnapshot` on exe exit). Catalog load order: `%LOCALAPPDATA%\OpenRGB\game_wrappers\gw_session_catalog.txt`, then the copy embedded in the plugin qrc, then a tiny builtin list.

Catalog: `%LOCALAPPDATA%\OpenRGB\game_wrappers\gw_session_catalog.txt` (edit to add titles).
