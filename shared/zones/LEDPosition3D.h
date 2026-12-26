// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LEDPOSITION3D_H
#define LEDPOSITION3D_H

#include <string>
#include "RGBController.h"

struct Vector3D
{
    float x;
    float y;
    float z;
};

/* An axis-aligned box grown point by point; empty until the first Add. */
struct Bounds3D
{
    Vector3D lo{0.0f, 0.0f, 0.0f};
    Vector3D hi{0.0f, 0.0f, 0.0f};
    bool     valid = false;

    void Add(const Vector3D& p)
    {
        if(!valid)
        {
            lo = hi = p;
            valid = true;
            return;
        }
        lo = {lo.x < p.x ? lo.x : p.x, lo.y < p.y ? lo.y : p.y, lo.z < p.z ? lo.z : p.z};
        hi = {hi.x > p.x ? hi.x : p.x, hi.y > p.y ? hi.y : p.y, hi.z > p.z ? hi.z : p.z};
    }
    /** A side thinner than nothing much reaches `half` out from its middle. */
    void WidenFlatSides(float half)
    {
        const Vector3D mid = Centre();
        if(hi.x - lo.x < 0.001f)
        {
            lo.x = mid.x - half;
            hi.x = mid.x + half;
        }
        if(hi.y - lo.y < 0.001f)
        {
            lo.y = mid.y - half;
            hi.y = mid.y + half;
        }
        if(hi.z - lo.z < 0.001f)
        {
            lo.z = mid.z - half;
            hi.z = mid.z + half;
        }
    }
    Vector3D Centre() const { return {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f}; }
};

struct Rotation3D
{
    float x;
    float y;
    float z;
};

struct Transform3D
{
    Vector3D    position;
    Rotation3D  rotation;
    Vector3D    scale;
};

/*---------------------------------------------------------*\
| preview_color before any frame has set it. OpenRGB        |
| colours use only the low three bytes (0x00BBGGRR), so     |
| this can never be a real colour.                          |
\*---------------------------------------------------------*/
#define LED_PREVIEW_UNSET 0xFF000000u

struct LEDPosition3D
{
    RGBControllerInterface*  controller;
    unsigned int    zone_idx;
    unsigned int    led_idx;
    Vector3D        local_position;
    Vector3D        world_position;
    RGBColor        preview_color;
    /* Action Editor afterglow: colour at trail_start_ms, fading to black over trail_ms. */
    RGBColor        trail_color = 0;
    int             trail_ms = 0;
    int             trail_start_ms = 0;
    /* Action frame this LED was last cleared in (composite frames clear once). */
    unsigned int    frame_stamp = 0;
    /* Action Editor mix in linear light for frame mix_stamp; preview_color is its 8-bit
       display copy. Stacked layers blend here at full precision. */
    float           mix_r = 0.0f;
    float           mix_g = 0.0f;
    float           mix_b = 0.0f;
    unsigned int    mix_stamp = 0;
};

class VirtualController3D;

struct ControllerTransform
{
    RGBControllerInterface*      controller;
    VirtualController3D* virtual_controller;
    Transform3D         transform;
    std::vector<LEDPosition3D> led_positions;
    RGBColor            display_color;
    bool                hidden_by_virtual;

    float               led_spacing_mm_x;
    float               led_spacing_mm_y;
    float               led_spacing_mm_z;

    int                 granularity;
    int                 item_idx;
    int                 linked_reference_point_index = -1;

    bool                world_positions_dirty;
    /* What the last UpdateWorldPositions used: EnsureWorldPositions recomputes when the flag
       is set or any of these moved, so an edit that forgot the flag is still picked up. */
    Transform3D         world_positions_from = {};
    size_t              world_positions_led_count = 0;
    bool                world_positions_valid = false;
    /** How far its lights usually are from the next one, in the room (UpdateWorldPositions); 0 for a single light. */
    float               light_gap = 0.0f;

    /** This placed device's light output at full white, lumens (0 = not set). For custom
        controllers their own setting wins; this covers regular devices. */
    float               light_output_lm = 0.0f;

    /** Not connected (or a custom controller whose file is gone): it has no lights, and keeps its
        place, and what zones and layers aim at it, until it is back. */
    bool IsWaiting() const { return !controller && !virtual_controller; }
    /* What finds it again. */
    std::string         saved_name;
    std::string         saved_display_name;
    std::string         saved_location;
    bool                saved_custom = false;
};

#endif
