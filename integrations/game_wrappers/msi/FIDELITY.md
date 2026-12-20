# MSI Ambient Link — fidelity matrix

Scope: future `integrations/game_wrappers/msi/` shim + plugin `FeedMode::Msi` / source `msi:<exe>`.
Host Mystic Light SDK (`MLAPI_*`) is **out of scope** for diverting game lighting.

## 1. Sources

| Tag | Source |
|-----|--------|
| [M] | MSI Ambient Link marketing pages (partner game list, Game Sync enable steps) |
| [S] | Mystic Light SDK PDF / `MysticLight_SDK.dll` (device control — wrong direction) |
| [G] | Game binary + in-folder DLLs (not yet captured — no Ambient Link title installed on RE machine) |

## 2. Checklist

| Id | Claim | Evidence | Ours | Status | How to verify |
|----|-------|----------|------|--------|---------------|
| M-01 | Partner games list (Odyssey…MHW) | [M] | README table | MATCH | Cross-check MSI pages |
| M-02 | In-game toggle under Options → 3rd Party → MSI | [M] | n/a | MATCH | Odyssey/Valhalla options |
| M-03 | Game loads a dedicated Ambient Link / sync DLL | [G] missing | not built | MISSING | Module list + ProcMon |
| M-04 | DLL export / call surface (colour vs named effect) | [G] missing | not built | MISSING | Tee shim + capture log |
| M-05 | Frame mapping to GW01 DeviceGrid vs SemanticCue | guess | not built | MISSING | Capture during combat/UI |
| M-06 | Source tag `msi:<exe>` (24-byte truncation) | our wire | planned | MISSING | Long Shipping exe |
| M-07 | Session end (Detach / UnInit → pkt 13) | pattern | planned | MISSING | Exit soak |
| M-08 | Coexistence with Chroma/iCUE on same exe | [M] dual partners | preferred_system picker | PARTIAL | Picker shipped; shim TBD |
| M-09 | Install script + `.openrgb.bak` | pattern | not built | MISSING | Mirror icue/lightfx |
| M-10 | Catalog vendor `msi` | planned | session monitor parse ready | PARTIAL | Add rows after exe names known |

Counts: MATCH 2, PARTIAL 2, MISSING 6 (10 rows). Update after first game RE.

## 3. Wire sketch (planned)

- Prefer reuse of **Wash destination map** (`FeedMode::Msi` + Keyboard 1×1) unless RE shows a matrix or named-cue vocabulary rich enough for SemanticCue type 4.
- Do **not** call `MLAPI_SetLedColor` against the user’s MSI hardware from the shim — push GW01 only.
