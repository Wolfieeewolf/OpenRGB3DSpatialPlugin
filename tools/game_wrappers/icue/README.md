# Corsair iCUE Game Integration (stub — after Logitech / LightFX)

**Status:** parked. Build **Logitech** and **LightFX** first.

Official iCUE game integration is **CgSDK** + profiles under  
`C:\ProgramData\Corsair\CUE\GameSdkEffects` (`SetGame` / `SetState` / `SetEvent`) — not CueSDK device paint.  
Official title list: [Corsair iCUE RGB Integration](https://www.corsair.com/us/en/explorer/gamer/ambient-lighting/what-pc-games-support-icue-rgb-integration/).

When this lane is built, keep everything iCUE-specific here and emit shared `GW01` via [`../common/`](../common/).

**Also parked (later / optional):** MSI Ambient Link — Ubisoft event→preset lighting through Mystic Light; overlaps Far Cry / Division titles that already have Chroma or iCUE. Do not run two wrappers for the same game.

Do not put iCUE code under `razer/`, `logitech/`, or `common/`.
