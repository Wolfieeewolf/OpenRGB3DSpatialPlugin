// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialEffect3D.h"

#include "Colors.h"
#include "Geometry3DUtils.h"
#include "GpuRoomGridOverlay.h"
#include "RoomLayout.h"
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

    if(GetRainbowMode())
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
        case REF_MODE_CUSTOM_POINT:
            return custom_reference_point;
        case REF_MODE_TARGET_ZONE_CENTER:
            return grid.zone_centre;
        case REF_MODE_WORLD_ORIGIN:
            return {0.0f, 0.0f, 0.0f};
        case REF_MODE_LED_CENTROID:
            return grid.mapped_lights;
        case REF_MODE_ROOM_CENTER:
            return grid.room_centre;
        case REF_MODE_BOX_CENTER:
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
    return std::pow(normalized, 1.35f) * fineness_;
}

float SpatialEffect3D::GetNormalizedSize() const
{
    /* Feature size inside the effect (ring width, blob radius, shader zoom). Not occupancy.
     * Slider 100 = 1.0, 200 = 2.0. */
    return std::max(0.05f, effect_size / 100.0f) / std::sqrt(fineness_);
}

float SpatialEffect3D::GetNormalizedScale() const
{
    /* Occupancy in the room/layout. 100 = fill the grid from the Spatial Anchor. */
    return effect_scale / 100.0f;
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
    /* Unclamped: LEDs outside the room stay outside, so the effect's own "outside = unlit" test still
       sees them. */
    const int blocks = Geometry3D::SamplingBlocks(resolution_pct);
    const float nx = Geometry3D::BlockMiddle01(GridAxisToUnitUnclamped(x, grid.min_x, grid.max_x), blocks);
    const float ny = Geometry3D::BlockMiddle01(GridAxisToUnitUnclamped(y, grid.min_y, grid.max_y), blocks);
    const float nz = Geometry3D::BlockMiddle01(GridAxisToUnitUnclamped(z, grid.min_z, grid.max_z), blocks);
    x = grid.min_x + nx * sx;
    y = grid.min_y + ny * sy;
    z = grid.min_z + nz * sz;
}

/** Whether a place in the effect's box (0..1) is in its shape, see shapeNd in layers/layer.glsl. */
static bool InsideShape(const Vector3D& p01, int shape)
{
    constexpr float kEdge = 1.0001f; /* a light right on the edge is inside */
    const float x = 2.0f * p01.x - 1.0f;
    const float y = 2.0f * p01.y - 1.0f;
    const float z = 2.0f * p01.z - 1.0f;
    const float round = std::sqrt(x * x + z * z);
    const float high = std::fabs(y);
    switch(shape)
    {
    case 1:
        return std::sqrt(x * x + y * y + z * z) <= kEdge;
    case 2:
        return std::max(round, high) <= kEdge;
    case 3:
        return std::max(round / std::max(std::clamp(0.5f * (1.0f - y), 0.0f, 1.0f), 1e-4f), high) <= kEdge;
    case 4:
        return std::max({x + y + z, x - y - z, y - x - z, z - x - y}) <= kEdge;
    default:
        return std::max({std::fabs(x), high, std::fabs(z)}) <= kEdge;
    }
}

void SpatialEffect3D::SnapToSampling(float& x, float& y, float& z, const GridContext3D& grid) const
{
    /* A relay's emitters are sampled exactly where they are. */
    if(effect_room_output_role_ == SpatialRoom::SpatialRoomOutputRole::EmitterRelay || !UsesSpatialSamplingQuantization()
       || GetSamplingResolution() >= 100u)
    {
        return;
    }
    Vector3D middle{x, y, z};
    ApplySpatialSamplingQuantization(middle.x, middle.y, middle.z, grid, GetSamplingResolution());
    const GpuField::Place place = VolumePlace(grid);
    const int shape = effect_volume_tools_unlocked ? effect_volume_shape : (int)VOLUME_SHAPE_BOX;
    if(InsideShape(PlaceOf(place, middle), shape) == InsideShape(PlaceOf(place, {x, y, z}), shape))
    {
        x = middle.x;
        y = middle.y;
        z = middle.z;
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

float SpatialEffect3D::GetScaledDetail() const
{
    return GetNormalizedDetail() * 8.0f;
}

float SpatialEffect3D::CalculateProgress(float time) const
{
    return time * GetMotionHz();
}

float SpatialEffect3D::OutputGain() const
{
    return std::pow(effect_intensity / 200.0f, 0.7f) * 1.7f * follow_music_.Gain();
}

float SpatialEffect3D::OutputGamma() const
{
    /* 0 leaves it as it is, higher is more contrast. */
    return std::pow(2.0f, effect_sharpness / 100.0f);
}

void SpatialEffect3D::FillOverlayOutput(GpuRoomGridOverlayLayer& out, const GridContext3D& grid) const
{
    out.output_gain  = OutputGain();
    out.output_gamma = OutputGamma();
    out.output_cells = UsesSpatialSamplingQuantization() ? (float)Geometry3D::SamplingBlocks(effect_sampling_resolution) : 0.0f;
    out.surfaces     = effect_surface_mask;
    /* An anchor away from the middle moves where the effect comes from, not what it fills. */
    out.inside_box   = UseLightsGrid() && reference_mode != REF_MODE_BOX_CENTER;
    const float low[3]  = {grid.min_x, grid.min_y, grid.min_z};
    const float high[3] = {grid.max_x, grid.max_y, grid.max_z};
    std::copy(low, low + 3, out.room_min);
    std::copy(high, high + 3, out.room_max);
}

RGBColor SpatialEffect3D::PostProcessColorGrid(RGBColor color) const
{
    const float factor = OutputGain() * (effect_brightness / 100.0f);
    if(factor <= 0.0f)
    {
        return 0x00000000;
    }
    int r = std::min(255, (int)(RGBGetRValue(color) * factor));
    int g = std::min(255, (int)(RGBGetGValue(color) * factor));
    int b = std::min(255, (int)(RGBGetBValue(color) * factor));

    if(effect_sharpness != 0)
    {
        const float gamma = OutputGamma();
        const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
        if(lum > 0.25f)
        {
            const float scale = std::pow(lum / 255.0f, gamma) * 255.0f / lum;
            r = std::min(255, (int)(r * scale + 0.5f));
            g = std::min(255, (int)(g * scale + 0.5f));
            b = std::min(255, (int)(b * scale + 0.5f));
        }
    }
    return ToRGBColor(r, g, b);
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
    const float scale_pct = GetNormalizedScale();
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

Vector3D SpatialEffect3D::PlaceOf(const GpuField::Place& place, const Vector3D& p)
{
    float at[3];
    for(int axis = 0; axis < 3; ++axis)
    {
        const float* const row = place.rows[axis];
        at[axis] = row[0] * p.x + row[1] * p.y + row[2] * p.z + row[3];
    }
    return {at[0], at[1], at[2]};
}

void SpatialEffect3D::DescribeRoom(GpuField& field, const GridContext3D& grid, int room_layout) const
{
    EffectGridAxisHalfExtents half{1.0f, 1.0f, 1.0f};
    GetVolumeHalfExtents(grid, half.hw, half.hh, half.hd);
    const float med = std::max(EffectGridMedianOfHalfExtents(half), 1e-4f);
    const Vector3D shape = RoomLayout::Proportions(room_layout, {std::max(0.25f, 2.0f * half.hw / med),
                                                                 std::max(0.25f, 2.0f * half.hh / med),
                                                                 std::max(0.25f, 2.0f * half.hd / med)});
    field.SetProportions(shape.x, shape.y, shape.z);
    field.SetRoomLayout(room_layout);
    const GpuField::Place place = VolumePlace(grid);
    std::vector<Vector3D> lights;
    for(const Vector3D& spot : grid.light_spots)
    {
        const Vector3D at = RoomLayout::At(room_layout, PlaceOf(place, spot));
        /* A mirrored room puts two lights in one place: the gap between them says nothing. */
        const bool taken = std::any_of(lights.begin(), lights.end(), [&at](const Vector3D& other) {
            return std::fabs(other.x - at.x) + std::fabs(other.y - at.y) + std::fabs(other.z - at.z) < 0.01f;
        });
        if(room_layout == RoomLayout::AsMade || !taken)
        {
            lights.push_back(at);
        }
    }
    field.SetLights(lights, PlaceOf(place, {grid.min_x, grid.min_y, grid.min_z}),
                    PlaceOf(place, {grid.max_x, grid.max_y, grid.max_z}));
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
