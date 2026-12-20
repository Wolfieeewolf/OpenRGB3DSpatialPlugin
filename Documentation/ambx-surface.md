# amBX surface catalog (frozen)

Local inventory of Philips amBX on this machine + how OpenRGB attaches.
**Catalog first, then assemble once** — do not thrash face DLLs; put behavior in the shared engine.

Machine root: `C:\Program Files (x86)\amBX`  
OpenRGB Aside: `%LOCALAPPDATA%\OpenRGB\ambx\`  
Repo faces: `integrations/game_wrappers/ambx/`

Status: **Known** = we capture onto GW01/AmbxAux · **Partial** = hooked but incomplete · **Unknown** = need gap RE · **Skip** = hardware/USB only (not needed for OpenRGB-only)

---

## Frozen wire contract

| Channel | Frame | Layout |
|---------|-------|--------|
| Lights | GW01 `DeviceGrid` (`frame_type=2`) | Keyboard 9×3 ColorRef = Top/Mid/Bot × compass |
| Fan / rumble / wave | GW01 `AmbxAux` (`frame_type=3`) | 9×RGB = (fan, rumble, speed)×255, then 9×`uint8` wave id |

All faces must emit through `AmbxCube` + `gw_udp_emit`. No parallel aux merges.

---

## Frozen face ABIs (OpenRGB owns these names)

| Face file games see | Our artifact | Load style | Philips needed for OpenRGB emit? |
|---------------------|--------------|------------|----------------------------------|
| `ambxrt.dll` | `ambx_shim` | Drop-in beside SDK / Test Tool | **No** |
| `amBX_InterfacesCOM.dll` (CamBXCOM CLSID `{8C779023-…}`) | `ambx_com` | COM InprocServer32 (register once) | **No** in `-Mode local` |
| `amBXLink.dll` / Zinc `*fspext.dll` / `0.mdd` | `ambx_link` + in-proc hooks in `ambx_com` | Beside-exe or `%TEMP%` patch | **No** for emit (forward optional) |
| Soft screen/audio | `ambx_soft_capture.exe` + watcher | Process watch | **No** |
| `amBXEngineWMP.dll` | `ambx_hooks` forward+hook **or** soft meter | Audio FXGen | Prefer soft; Philips forward optional |

**Shim thrash rule:** After this catalog, change face DLLs only for missing thin ABI. Behavior → `ambx_player` / `ambx_cube` / `gw_udp_emit`.

---

## Install tree map

### Runtime / System (`System\`)

| File | Role | Our face | Status |
|------|------|----------|--------|
| `amBX_Engine.exe` | Philips effect engine process | — (replaced by our player+emit) | Skip for OpenRGB-only |
| `amBX_Interfaces.dll` | `amBX_EntryPoint` (native entry) | Related to COM/runtime | Partial (COM path covers clients) |
| `amBX_IPCClient.dll` / `amBX_IPCServer.dll` | IPC between AppMgr / engine | Thin forward exists | Partial — no GW emit yet |
| `amBX_Platform.dll` / `amBX_General.dll` | Threads, mutex, debug | — | Skip |
| `amBXLink.dll` (aside copy) | Flash/Zinc extension API | `ambx_link` + COM hooks | Known |

### COM

| Item | Role | Status |
|------|------|--------|
| CamBXCOM `{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}` | COM titles + Zinc via registered DLL | Known (`ambx_com` local) |
| Flat EngineClient / AppClient / Core tables | Proxy path | Partial (proxy debug only) |

### Games (`Games\`) — stock, do not patch EXEs

| Title | EXE | Beside DLL | Entry | Status |
|-------|-----|------------|-------|--------|
| amOEBA | `amOEBA.exe` | `amBXLink.dll` | Zinc → FunctionTwo / Set* (often `*fspext.dll` in `%TEMP%`) | Known |
| amBX Defender | `amBX Defender.exe` | `amBXLink.dll` | Zinc → `0.mdd` mangled FunctionTwo/Setup | Known |
| OneShot demos (BBB / Elephants Dream / OFP) | `amBX_Demo-*.exe` | (none; CamBXCOM) | `amBX Viewer` + resource `CONTENT\CHAPTER1.AMBX` (XOR key `"amBX"`) | Known — `AmbxXor` + COM auto-load on Connect/RegisterApp → GW01 |

### SDK (`amBX SDK (February 2009)\`)

| Item | Role | Status |
|------|------|--------|
| `amBX_API\Include\IamBX*.h` | Official ABI: createLight/Fan/Rumble/Event/Movie | Known (shim implements) |
| `amBX_API\Lib\ambxrt.dll` | Stock runtime loader | Replaced by our `ambx_shim` |
| `amBX_Effects_Library\**\*.amBX_bn` (~204 files) | Pre-authored effects (lights/fan/rumble) | **Known**: XOR markup plays fully (all 204 checked); `type=2` trailer = Effect Editor project data |
| Tools (Effect Editor, Test Tool, Virtual amBX) | Dev / smoke | Test Tool → `ambxrt` shim Known |

### Audio FXGen

| File | Role | Status |
|------|------|--------|
| `amBXEngineWMP.dll` | WMP visualization engine | Partial (forward+hook or soft) |
| `amBXVisualization.dll` | WMP plugin | Soft/meter interim |
| `amBXSettingsPlugin.dll` | Settings UI | Skip |
| `xerces-c_2_8.dll` | XML | Skip |

### Gaming FXGen

| File | Role | Status |
|------|------|--------|
| `FxMeanColor.dll`, `Fx001`…`Fx034.dll` | Screen/mean-color / FX plugins | Soft / mean-color Partial (lights only) |
| `Dx8/9/10Interceptor.dll`, `OpenGLInterceptor.dll` | Hook D3D/GL present | SoftEmit lights Partial |
| `amBXAppMgr.exe` | App association / profiles | Skip for OpenRGB emit |

### Illuminate

| File | Role | Status |
|------|------|--------|
| `Illuminate.exe` | Desktop ambience | Soft `--desktop` Known (lights) |

### Effects / UserInterface

| Item | Role | Status |
|------|------|--------|
| `Effects\` Creator / Event Manager | Authoring | Skip / later FX play via `.amBX_bn` |
| `UserInterface\DirectControl.exe` + `Scenes\*.xml` | Room UI / scenes (~15 scenes) | Unknown as feed; UI study only so far |
| `ConfigurationData.xml` | Brightness etc. | Skip |

### Device Drivers / Hardware (USB stack)

| Item | Role | Status |
|------|------|--------|
| `Philips_amBX_USB_HAL.exe` + WinDriver | Real hardware | **Skip** — OpenRGB replaces devices |
| `Assets\amBX_Rumbler\*.ast` | Waveform sample tables for hardware rumbler | Useful **names** for `AmbxWave` ids; waveforms already named in markup |
| `Effects\amBX_RGB_light\amBX_fade.fx` | Fade effect asset | Known — markup `amBX_fade`; live SetFade applies |

---

## SDK API facets → wire

| SDK / extension call | Facet | Wire | Status |
|----------------------|-------|------|--------|
| `createLight` + `setCol` / height | RGB + height | GW01 | Known (shim) |
| `createFan` + intensity | Fan | AmbxAux | Known (`EmitFrameAux`) |
| `createRumble` + name/speed/intensity | Rumble + wave | AmbxAux | Known — live `Rumble.name` → wave id |
| `createEvent` / `createMovie` + markup / bn | Scripts | GW01+Aux via player | Known markup; type=2 trailer **Partial** (name Known, keyframes Unknown) |
| Zinc `FunctionTwo` / `SendScript` | Markup scripts | GW01+Aux | Known |
| Zinc `SetLight` / `SetFan` / `SetRumble` / `SetFade` | Live | GW01+Aux | Known — SetFade fades live lights → black |
| WMP `SendScriptForeground` | Spectral scripts | GW01+Aux | Partial hook; soft `--meter` Known interim |
| Soft desktop/meter | Synthetic lights | GW01 only | Known — no fake fan/rumble |

---

## Titles attach cheat-sheet

| Title class | What to install | Face |
|-------------|-----------------|------|
| Zinc Flash (amOEBA, Defender) | `install_ambx_bridge.ps1 -Mode local` + Aside `amBXLink.dll`; watcher patches fspext | COM hooks + link |
| SDK / Test Tool | Copy `ambxrt.dll` shim beside app | `ambx_shim` |
| COM native games | Same COM register | `ambx_com` |
| **Brothers in Arms: Hell's Highway** | CamBXCOM (`local`); PhysX 2.8 DLLs beside `biahh.exe` | `ambx_com` — see HH note below |
| **ToCA Race Driver 3** (Steam `11500`) | CamBXCOM (`local`); `gamedata\ambience\ambience.jpk` (JPAK) | same COM — see RD3 note; launcher `Launch_rd3_openrgb.cmd` |
| Illuminate | Watcher auto soft `--desktop` | soft |
| WMP | Soft meter **or** elevated WMP hook | soft / WMP face |
| New amBX game | Identify load (ambxrt vs COM vs amBXLink) → reuse face; **do not** add a 5th emit stack | — |

### Brothers in Arms HH (native `UAmBXManager` in `biahh.exe`)

Not UnrealScript — native thunks in the EXE. Flow: `CoCreateInstance(CamBXCOM)` → `InitAmBX` → `PlayMovie` / `PlayEvent` / combat helpers.

| Native | Ambience asset |
|--------|----------------|
| `PlayMovie` / `PreloadMovie` | `SumacGame\Ambience\Cinematics\<name>.ambx` (+ `.retr` / `.time`) |
| `PlayEvent` / `PlayEventAlways` | `Ambience\Events\<name>.ambx` (catalog `Events.ini`) |
| `InitAmBX` | `Ambience\Preload\PreloadMedia.amBX` |
| App id | `BiAHH` |

HH files are scrambled (keytable in `biahh.exe`); `AmbxHh` decodes → markup → GW01. COM: auto `PlayMovie` name→Cinematics (on); `PlayEvent` on by default (`OPENRGB_AMBX_HH_PLAY=0` to opt out; short names strobe). Host IAT `CreateFileW` **and** `CreateFileA` sniff `Ambience\Events|Cinematics\*.ambx` (bare basename + `/` ok); `BinkOpen` maps `Movies\*.bik` → matching cinematic. Exclusive cinematic packs **Clear** before the next movie/event (`hh.clear`) so boot logos / FoS_Intro do not wash menus. No fspext JMP hooks inside `biahh.exe`. Launch: `Launch_biahh_openrgb.cmd` also restores PhysX 2.8 DLLs beside the exe (swaps `.openrgb_new` COM on start).

### ToCA Race Driver 3 (`RD3.exe`, app id `ToCA3`)

Same CamBXCOM local face as HH. Ambience lives in one JPAK (`gamedata\ambience\ambience.jpk`) — 55 plaintext `.ambx` + matching `.retr`, indexed by `scripts.ini` (`seq_*`, `menu`, `loading_screen`, `intr_toca`, logos…).

| Hook | Behavior |
|------|----------|
| `RegisterApp` | `AmbxJpak` loads pack; plays `menu.ambx` (preload smoke; `OPENRGB_AMBX_RD3_PRELOAD=0` skips) |
| Script switch | Playing any non-`menu` key **Clears** the sticky exclusive menu first (`rd3.clear_menu`) — otherwise red/brown menu wash never yields |
| COM string args | Name → JPAK `.ambx` (e.g. `seq_06`, `intr_toca`) |
| Device spoof | Per-location createLight/Fan/Rumble with real `setCol` → `LiveSetLightMask` (GameAmbience `amBX_road` / crash). getEnabled=`ENABLED=0` |
| Bink | Host IAT `BinkOpen` (+ export JMP fallback) → basename → JPAK play (`rd3.bink`) |
| CreateFile | Host IAT `CreateFileW` also sniffs `.bik` paths (cutscene open without BinkOpen) |
| Heights | RD3 `.ambx` has **no** Top/Mid/Bot tags — `Lwhite`/`Mwhite`/`Hwhite` are asset names, not strata. All bands painted the same (correct) |
| Config | `savedata\pchardwareconfig.ini` `[amBX]` — `FansEnabled` / rumble enables / `Quality=1` (launcher forces these) |
| HH scramble | **Off** for `RD3.exe` (ASCII false-positives) |
| fspext hooks | Disabled for RD3 |

Live proof: `rd3.bootstrap` → `rd3.preload menu.ambx` → later `rd3.bink`/`rd3.play`/`Light.setCol` + `rd3.clear_menu` → track colours. OpenRGB SDK `:6742` (pkt 12) must be on.

---

## Open gaps (gap-driven RE only)

1. ~~`.amBX_bn` type=2 keyframes~~ done: the trailer is editor data, not needed to play  
2. ~~Live `SetFade` → engine blend~~ done  
3. ~~Shim live rumble → wave ids~~ done  
4. ~~WMP without Philips~~ soft `--meter` via watcher; full spectral→markup still optional  
5. DirectControl / scene XML as optional feed  
6. IPCClient path emitting GW01 (low priority if COM/Zinc cover titles)

### type=2 trailer (Known metadata)

After XOR markup chunks, most library `.amBX_bn` files end with:

`BE u32 type=2` · `u32` · `u32=4` · `u32=1` · `u32=1` · `u8 namelen` · ASCII `"effect.ambx"` · opaque keyframe/channel payload.

Play path uses markup only; trailer is logged, never executed as script.

**Verdict (2026-12-16):** the trailer is the amBX Effect Editor's own project
copy of the effect, not extra playback data. It holds the same objects (state
names, locations such as `n ne nw`, importance), assets (colour names, the
percent value, the editor's colour as doubles) and effects (`amBX_fade` plus
duration) as the markup, sometimes with editor leftovers the author never
exported. All 204 library files decode to complete markup and play in
`ambx_play` with no failures (lights 475, rumble 129, fan 37 type uses). The
trailer only matters for round-tripping files back into the Effect Editor.
