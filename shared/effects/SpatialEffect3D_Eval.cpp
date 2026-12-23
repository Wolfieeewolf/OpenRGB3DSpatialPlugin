// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialEffect3D.h"

#include "Colors.h"
#include "Geometry3DUtils.h"
#include <algorithm>
#include <cmath>

RGBColor SpatialEffect3D::GetRainbowColor(float hue) const
{
    hue = std::fmod(hue, 360.0f);
    if(hue < 0)
    {
        hue += 360.0f;
    }

    float c = 1.0f;
    float x = c * (1.0f - std::fabs(std::fmod(hue / 60.0f, 2.0f) - 1.0f));

    float r, g, b;
    if(hue < 60) { r = c; g = x; b = 0; }
    else if(hue < 120) { r = x; g = c; b = 0; }
    else if(hue < 180) { r = 0; g = c; b = x; }
    else if(hue < 240) { r = 0; g = x; b = c; }
    else if(hue < 300) { r = x; g = 0; b = c; }
    else { r = c; g = 0; b = x; }

    return ToRGBColor((int)(r * 255), (int)(g * 255), (int)(b * 255));
}

RGBColor SpatialEffect3D::GetColorAtPosition(float position) const
{
    position = std::clamp(position, 0.0f, 1.0f);

    if(rainbow_mode)
    {
        return GetRainbowColor(position * 360.0f);
    }

    if(colors.empty())
    {
        return COLOR_WHITE;
    }

    if(colors.size() == 1)
    {
        return colors[0];
    }

    float scaled_pos = position * (colors.size() - 1);
    int index = (int)scaled_pos;
    float frac = scaled_pos - index;

    if(index >= (int)colors.size() - 1)
    {
        return colors.back();
    }

    RGBColor color1 = colors[index];
    RGBColor color2 = colors[index + 1];

    int b1 = RGBGetBValue(color1);
    int g1 = RGBGetGValue(color1);
    int r1 = RGBGetRValue(color1);

    int b2 = RGBGetBValue(color2);
    int g2 = RGBGetGValue(color2);
    int r2 = RGBGetRValue(color2);

    int r = (int)(r1 + (r2 - r1) * frac);
    int g = (int)(g1 + (g2 - g1) * frac);
    int b = (int)(b1 + (b2 - b1) * frac);

    return ToRGBColor(r, g, b);
}

Vector3D SpatialEffect3D::GetReferencePointGrid(const GridContext3D& grid) const
{
    switch(reference_mode)
    {
        case REF_MODE_USER_POSITION:
            return global_reference_point;
        case REF_MODE_CUSTOM_POINT:
            return custom_reference_point;
        case REF_MODE_TARGET_ZONE_CENTER:
            if(grid.has_anchor_override)
            {
                return {grid.anchor_override_x, grid.anchor_override_y, grid.anchor_override_z};
            }
            return {grid.center_x, grid.center_y, grid.center_z};
        case REF_MODE_WORLD_ORIGIN:
            return {0.0f, 0.0f, 0.0f};
        case REF_MODE_LED_CENTROID:
            /* Baked controller-centre hub on the grid (RefreshMappedLightsAnchor). */
            if(grid.has_led_centroid)
            {
                return {grid.led_centroid_x, grid.led_centroid_y, grid.led_centroid_z};
            }
            return {grid.center_x, grid.center_y, grid.center_z};
        case REF_MODE_ROOM_CENTER:
        default:
            return {grid.center_x, grid.center_y, grid.center_z};
    }
}

Vector3D SpatialEffect3D::GetEffectOriginGrid(const GridContext3D& grid) const
{
    /* Gizmo writes an absolute origin while unlocked so the stack Spatial Anchor
       cannot yank the lit region off the wireframe every render tick. */
    if(HasVolumeWorldOrigin())
    {
        return effect_volume_world_origin_;
    }
    Vector3D base = GetReferencePointGrid(grid);
    float half_w = grid.width * 0.5f;
    float half_h = grid.height * 0.5f;
    float half_d = grid.depth * 0.5f;
    base.x += (effect_offset_x / 100.0f) * half_w;
    base.y += (effect_offset_y / 100.0f) * half_h;
    base.z += (effect_offset_z / 100.0f) * half_d;
    return base;
}

float SpatialEffect3D::GetSpeed01() const
{
    float normalized = std::clamp(effect_speed / 200.0f, 0.0f, 1.0f);
    return std::pow(normalized, 1.35f);
}

float SpatialEffect3D::GetNormalizedSpeed() const
{
    /* 0..100 keeps the tuned normal pace (Speed 100 = real seconds for u_time).
       100..200 rises exponentially so 200 is 5x Speed 100, not 2.55x. */
    if(effect_speed <= 100)
    {
        return GetSpeed01();
    }
    const float at100 = std::pow(0.5f, 1.35f);
    const float over = std::clamp((effect_speed - 100.0f) / 100.0f, 0.0f, 1.0f);
    return at100 * std::pow(5.0f, over);
}

float SpatialEffect3D::GetNormalizedFrequency() const
{
    float normalized = std::clamp(effect_frequency / 200.0f, 0.0f, 1.0f);
    return std::pow(normalized, 1.35f);
}

float SpatialEffect3D::GetNormalizedDetail() const
{
    float normalized = std::clamp(effect_detail / 200.0f, 0.0f, 1.0f);
    return std::pow(normalized, 1.35f);
}

float SpatialEffect3D::GetNormalizedSize() const
{
    /* Feature size inside the effect (ring width, blob radius, shader zoom). Not occupancy.
     * Slider 100 = 1.0, 200 = 2.0. */
    return std::max(0.05f, effect_size / 100.0f);
}

float SpatialEffect3D::GetNormalizedScale() const
{
    /* Occupancy in the room/layout. 100 = fill the grid from the Spatial Anchor. */
    float normalized = effect_scale / 100.0f;

    if(scale_inverted)
    {
        if(normalized <= 1.0f)
        {
            normalized = 1.0f - normalized;
        }
        else
        {
            float extra = normalized - 1.0f;
            normalized = std::max(0.0f, 1.0f - extra);
        }
    }

    return std::max(0.0f, normalized);
}

unsigned int SpatialEffect3D::CombineMediaSampling(unsigned int local_detail_percent) const
{
    const unsigned int g = std::min(100u, effect_sampling_resolution);
    const unsigned int l = std::min(100u, local_detail_percent);
    return (unsigned int)std::clamp((int)((l * g + 50u) / 100u), 0, 100);
}

void ApplySpatialSamplingQuantization(float& x, float& y, float& z, const GridContext3D& grid, unsigned int resolution_pct)
{
    if(resolution_pct >= 100u)
    {
        return;
    }
    const float sx = std::max(1e-6f, grid.max_x - grid.min_x);
    const float sy = std::max(1e-6f, grid.max_y - grid.min_y);
    const float sz = std::max(1e-6f, grid.max_z - grid.min_z);
    /* Unclamped: snap to the same cell lattice but keep LEDs outside the room outside,
       so the effect's own "outside = unlit" test still sees them. */
    float nx = GridAxisToUnitUnclamped(x, grid.min_x, grid.max_x);
    float ny = GridAxisToUnitUnclamped(y, grid.min_y, grid.max_y);
    float nz = GridAxisToUnitUnclamped(z, grid.min_z, grid.max_z);
    constexpr int kVirtualCells = 128;
    Geometry3D::QuantizeNormalizedAxis01(nx, resolution_pct, kVirtualCells);
    Geometry3D::QuantizeNormalizedAxis01(ny, resolution_pct, kVirtualCells);
    Geometry3D::QuantizeNormalizedAxis01(nz, resolution_pct, kVirtualCells);
    x = grid.min_x + nx * sx;
    y = grid.min_y + ny * sy;
    z = grid.min_z + nz * sz;
}

void SpatialEffect3D::SnapToSampling(float& x, float& y, float& z, const GridContext3D& grid) const
{
    /* A relay's emitters are sampled exactly where they are. */
    if(effect_room_output_role_ != SpatialRoom::SpatialRoomOutputRole::EmitterRelay && UsesSpatialSamplingQuantization())
    {
        ApplySpatialSamplingQuantization(x, y, z, grid, GetSamplingResolution());
    }
}

float SpatialEffect3D::GetMotionHz() const
{
    if(effect_speed == 0)
    {
        return 0.0f;
    }
    return std::max(0.02f, GetNormalizedSpeed()) * 1.06f;
}

float SpatialEffect3D::MotionHzAtSpeed100()
{
    /* Same curve as GetMotionHz with effect_speed = 100: (100/200)^1.35 * 1.06 ≈ 0.4159. */
    static const float hz = std::max(0.02f, std::pow(0.5f, 1.35f)) * 1.06f;
    return hz;
}

float SpatialEffect3D::ColorCycleHzAtFrequency100()
{
    /* Same curve as GetColorCycleHz with effect_frequency = 100. */
    static const float hz = std::max(0.02f, std::pow(0.5f, 1.35f)) * 0.28f;
    return hz;
}

float SpatialEffect3D::GetColorCycleHz() const
{
    if(effect_frequency == 0)
    {
        return 0.0f;
    }
    return std::max(0.02f, GetNormalizedFrequency()) * 0.28f;
}

bool SpatialEffect3D::RequiresWorldSpaceCoordinates() const
{
    if(GetSpatialRoomMode() == SpatialRoom::SpatialRoomMode::EmissiveRelay)
    {
        return false;
    }
    return true;
}

bool SpatialEffect3D::UseZoneGrid() const
{
    return (effect_bounds_mode == (int)BOUNDS_MODE_TARGET_ZONE);
}

bool SpatialEffect3D::UseWorldGridBounds() const
{
    if(effect_bounds_mode == (int)BOUNDS_MODE_TARGET_ZONE)
    {
        return RequiresWorldSpaceCoordinates();
    }
    return RequiresWorldSpaceGridBounds();
}

float SpatialEffect3D::GetScaledDetail() const
{
    return GetNormalizedDetail() * 8.0f;
}

float SpatialEffect3D::GetHueBandDensity() const
{
    /* Spatial hue/ring density from Detail + Frequency only (no time/flash).
     * Both at 0 → 1.0 (soft single blend). High → many overlapping radial bands. */
    const float d01 = std::clamp(effect_detail / 200.0f, 0.0f, 1.0f);
    const float f01 = std::clamp(effect_frequency / 200.0f, 0.0f, 1.0f);
    return 1.0f + d01 * 40.0f + f01 * 24.0f + d01 * f01 * 16.0f;
}

float SpatialEffect3D::CalculateProgress(float time) const
{
    return time * GetMotionHz();
}

RGBColor SpatialEffect3D::PostProcessColorGrid(RGBColor color) const
{
    float intensity_normalized = effect_intensity / 200.0f;
    float intensity_mul = std::pow(intensity_normalized, 0.7f) * 1.7f;
    float brightness_mul = effect_brightness / 100.0f;
    float factor = intensity_mul * brightness_mul;
    if(factor <= 0.0f)
    {
        return 0x00000000;
    }

    unsigned char r = RGBGetRValue(color);
    unsigned char g = RGBGetGValue(color);
    unsigned char b = RGBGetBValue(color);
    int rr = (int)(r * factor);
    if(rr > 255)
    {
        rr = 255;
    }
    int gg = (int)(g * factor);
    if(gg > 255)
    {
        gg = 255;
    }
    int bb = (int)(b * factor);
    if(bb > 255)
    {
        bb = 255;
    }

    if(effect_sharpness != 0)
    {
        // 0 = passthrough. Higher = crisper / more contrast.
        // Old values below 100 darkened everything — that side of the scale is removed.
        const float gamma = std::pow(2.0f, effect_sharpness / 100.0f);
        float rf = (float)rr;
        float gf = (float)gg;
        float bf = (float)bb;
        float lum = 0.299f * rf + 0.587f * gf + 0.114f * bf;
        if(lum > 0.25f)
        {
            float lum_new = std::pow(lum / 255.0f, gamma) * 255.0f;
            float scale = lum_new / lum;
            rf = std::clamp(rf * scale, 0.0f, 255.0f);
            gf = std::clamp(gf * scale, 0.0f, 255.0f);
            bf = std::clamp(bf * scale, 0.0f, 255.0f);
            rr = (int)(rf + 0.5f);
            gg = (int)(gf + 0.5f);
            bb = (int)(bf + 0.5f);
            if(rr > 255)
            {
                rr = 255;
            }
            if(gg > 255)
            {
                gg = 255;
            }
            if(bb > 255)
            {
                bb = 255;
            }
        }
    }

    return ToRGBColor(rr, gg, bb);
}

Vector3D SpatialEffect3D::VolumeWorldDeltaToLocal(float dx, float dy, float dz) const
{
    /* Inverse of EffectVolume3D::LocalToWorld — same Euler matrix as controllers
       (Geometry3D::ComputeRotationMatrix), then undo shear. */
    Rotation3D rot;
    rot.x = effect_rotation_pitch;
    rot.y = effect_rotation_yaw;
    rot.z = effect_rotation_roll;
    float m[9];
    Geometry3D::ComputeRotationMatrix(rot, m);
    /* R^T * delta (column-vector convention used by RotateVector). */
    float lx = m[0] * dx + m[3] * dy + m[6] * dz;
    float ly = m[1] * dx + m[4] * dy + m[7] * dz;
    float lz = m[2] * dx + m[5] * dy + m[8] * dz;

    if(effect_volume_tools_unlocked)
    {
        ly -= effect_shear_yz * lz;
        lx -= effect_shear_xy * ly + effect_shear_xz * lz;
    }
    return {lx, ly, lz};
}

void SpatialEffect3D::GetVolumeHalfExtents(const GridContext3D& grid, float& hx, float& hy, float& hz) const
{
    const Vector3D origin = GetEffectOriginGrid(grid);
    const float cover_x = std::max(1e-4f, std::max(origin.x - grid.min_x, grid.max_x - origin.x));
    const float cover_y = std::max(1e-4f, std::max(origin.y - grid.min_y, grid.max_y - origin.y));
    const float cover_z = std::max(1e-4f, std::max(origin.z - grid.min_z, grid.max_z - origin.z));
    /* Volume tools treat Scale as absolute occupancy. scale_inverted is a pattern
       semantic and must not fight the gizmo OBB. */
    const float scale_pct = effect_volume_tools_unlocked
        ? std::max(0.01f, effect_scale / 100.0f)
        : std::max(0.01f, GetNormalizedScale());
    hx = std::max(1e-4f, cover_x * scale_pct * ((float)effect_scale_x / 100.0f));
    hy = std::max(1e-4f, cover_y * scale_pct * ((float)effect_scale_y / 100.0f));
    hz = std::max(1e-4f, cover_z * scale_pct * ((float)effect_scale_z / 100.0f));
}

GpuField::Place SpatialEffect3D::VolumePlace(const GridContext3D& grid) const
{
    const Vector3D origin = GetEffectOriginGrid(grid);
    float half[3] = {1.0f, 1.0f, 1.0f};
    GetVolumeHalfExtents(grid, half[0], half[1], half[2]);
    /* What one step along each of the room's axes is in the box. */
    const Vector3D steps[3] = {VolumeWorldDeltaToLocal(1.0f, 0.0f, 0.0f), VolumeWorldDeltaToLocal(0.0f, 1.0f, 0.0f),
                               VolumeWorldDeltaToLocal(0.0f, 0.0f, 1.0f)};
    GpuField::Place place;
    for(int axis = 0; axis < 3; ++axis)
    {
        float* const row = place.rows[axis];
        for(int i = 0; i < 3; ++i)
        {
            row[i] = 0.5f * (axis == 0 ? steps[i].x : axis == 1 ? steps[i].y : steps[i].z) / half[axis];
        }
        row[3] = 0.5f - row[0] * origin.x - row[1] * origin.y - row[2] * origin.z;
    }
    return place;
}

GpuField::Place SpatialEffect3D::RoomPlace(const GridContext3D& grid)
{
    const float low[3]  = {grid.min_x, grid.min_y, grid.min_z};
    const float high[3] = {grid.max_x, grid.max_y, grid.max_z};
    GpuField::Place place;
    for(int axis = 0; axis < 3; ++axis)
    {
        const float range = high[axis] - low[axis];
        const bool flat = range <= 1e-5f;
        place.rows[axis][axis] = flat ? 0.0f : 1.0f / range;
        place.rows[axis][3]    = flat ? 0.5f : -low[axis] / range;
    }
    return place;
}

bool SpatialEffect3D::IsPointOnActiveSurface(float x, float y, float z, const GridContext3D& grid) const
{
    if((effect_surface_mask & SURF_ALL) == SURF_ALL)
    {
        return true;
    }
    float d_floor = y - grid.min_y;
    float d_ceil = grid.max_y - y;
    float d_wxm = x - grid.min_x;
    float d_wxp = grid.max_x - x;
    float d_wzm = z - grid.min_z;
    float d_wzp = grid.max_z - z;
    float best = d_floor;
    int surf = SURF_FLOOR;
    if(d_ceil < best) { best = d_ceil; surf = SURF_CEIL; }
    if(d_wxm < best) { best = d_wxm; surf = SURF_WALL_XM; }
    if(d_wxp < best) { best = d_wxp; surf = SURF_WALL_XP; }
    if(d_wzm < best) { best = d_wzm; surf = SURF_WALL_ZM; }
    if(d_wzp < best) { surf = SURF_WALL_ZP; }
    return (effect_surface_mask & surf) != 0;
}
