// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LAMPARRAYLAYOUTS_H
#define LAMPARRAYLAYOUTS_H

#include <string>
#include <vector>

/* Physical layouts reported by HID LampArray devices (Windows Dynamic Lighting).

   OpenRGB drives these devices, but RGBController only carries a matrix map, so the size and
   each lamp's 3D position never reach plugins. Until OpenRGB passes them on, this reads them
   through Windows' own LampArray API: Windows reads the layout from the device when it is
   plugged in, so this sends nothing to the device and never sets a colour (OpenRGB keeps
   control). Windows only; other systems return an empty list. */

struct LampArrayLamp
{
    float x_mm = 0.0f;  /* from the box's left edge */
    float y_mm = 0.0f;  /* from the box's top edge, downwards */
    float z_mm = 0.0f;  /* from the box's front, backwards */
    unsigned int purposes = 0;  /* Windows LampPurposes flags (control, accent, branding, ...) */
    int red_levels = 0;
    int green_levels = 0;
    int blue_levels = 0;
    int gain_levels = 0;
    bool has_fixed_color = false;   /* lamp can only show one colour */
    unsigned int fixed_color = 0;   /* 0xRRGGBB */
    double update_latency_ms = 0.0;
    std::vector<int> virtual_keys;  /* Windows virtual-key codes bound to this lamp */
};

struct LampArrayLayout
{
    std::string device_name;
    std::string device_id;      /* Windows device ID (contains VID_xxxx&PID_yyyy); private, never saved */
    bool is_virtual = false;    /* made up by the maker's Windows driver, not reported by the device */
    unsigned int vendor_id = 0;
    unsigned int product_id = 0;
    int kind = 0;               /* Windows LampArrayKind */
    float width_mm = 0.0f;
    float height_mm = 0.0f;
    float depth_mm = 0.0f;
    unsigned int hardware_version = 0;
    double min_update_interval_ms = 0.0;
    bool is_enabled = false;        /* Dynamic Lighting on for this device */
    bool is_connected = false;
    double brightness_level = 1.0;  /* Dynamic Lighting brightness, 0..1 */
    bool supports_virtual_keys = false;
    std::vector<LampArrayLamp> lamps;
};

/* Blocking; runs the Windows calls on a worker thread, so it is safe from the UI thread. */
std::vector<LampArrayLayout> ReadLampArrayLayouts();

/* "Keyboard", "Speaker", ... for a LampArrayKind value. */
const char* LampArrayKindName(int kind);

/* "Control, Accent" ... for a LampPurposes flags value. */
std::string LampPurposesText(unsigned int purposes);

#endif
