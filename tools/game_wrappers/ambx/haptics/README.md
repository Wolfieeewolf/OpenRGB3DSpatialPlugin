# amBX fans and rumble

Both scripts need the OpenRGB build with the amBX fan/rumble add-ons (device-specific config keys
`fan_left`, `fan_right`, `rumble_left`, `rumble_right`, 0..255) and its SDK server started.

| Script | Route it tests |
|---|---|
| `ambx_sdk_haptics.py` | SDK client → packet 1130 → amBX. Modes `test`, `set FL FR RL RR`, `hold`, `off`. |
| `ambx_plugin_haptics_test.py` | GW01 AmbxAux → Spatial plugin → `AmbxHapticsOutput` → direct `SetDeviceSpecificConfiguration`. Needs a Game wrapper effect running. |

In the plugin, `engines/game/Game/AmbxHapticsOutput.cpp` maps the 9 AmbxAux cells to the kit:
W column (NW, W, SW) → left fan and left motor, E column → right, centre column → both.
The device holds a level until it changes; OpenRGB zeroes everything when it closes.
