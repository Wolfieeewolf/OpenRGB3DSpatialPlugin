# MSI Ambient Link

**Status:** scaffold — no game shim yet (needs RE against an Ambient Link title).

## What it is

**Ambient Link** is MSI’s game-sync path: partner titles push lighting into Mystic Light (and linked Nanoleaf / Hue). That is **not** the same as the host-side [Mystic Light SDK](https://us.msi.com/Landing/mystic-light-rgb-gaming-pc/download) (`MLAPI_*` / `MysticLight_SDK.dll`), which apps use to drive MSI hardware from outside the game.

Our lane will divert whatever **DLL the game LoadLibrary’s** for Ambient Link / Game Sync into GW01 (`msi:<exe>`), same SDK `:6742` pkt 12 path as every other wrapper.

## Partner games (MSI marketing)

| Title | Notes |
|-------|--------|
| Assassin’s Creed Odyssey | Dual Chroma / Ambient Link candidate |
| Assassin’s Creed Valhalla | Dual Chroma / Ambient Link candidate |
| Assassin’s Creed Mirage | Ambient Link via MSI Center update |
| Far Cry 6 | Dual systems likely |
| Watch Dogs Legion | Dual systems likely |
| Tom Clancy’s The Division 2 | Dual systems likely |
| Tom Clancy’s Ghost Recon Breakpoint | Dual systems likely |
| Monster Hunter: World (Iceborne) | Capcom partner |

When a title speaks **two** SDKs, use Game wrapper capture → **Lighting system** preferred picker (per game). Do not install two fighting shims without a preference.

## RE checklist (first installed title)

Default first target: **Assassin’s Creed Odyssey** (or whichever Ambient Link Ubisoft game is on disk).

1. Search the game folder for `*Mystic*`, `*Ambient*`, `*MSI*`, `LED*` DLLs; dump imports from the main exe.
2. With MSI Center Game Sync on, tee or ProcMon which module gets colour/effect calls.
3. Map calls → GW01 (wash 1×1 and/or SemanticCue — TBD from capture).
4. Source tag `msi:<exe>`; plugin `FeedMode::Msi`; Wash destination map unless RE shows a grid.
5. Catalog row + install script (mirror LightFX / iCUE).

## Build / install

Not yet. Placeholders for `msi_shim/` + `install_msi_shim.ps1` land after RE.

See [`FIDELITY.md`](FIDELITY.md).
