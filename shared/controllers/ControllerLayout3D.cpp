// SPDX-License-Identifier: GPL-2.0-or-later

#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "GridSpaceUtils.h"
#include "MatrixWiringOrder.h"
#include "SpatialLightingSceneProvider.h"
#include "VirtualController3D.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

/* Window thread only (effect loop, editors); see ControllerLayout3D::LayoutRevision. */
static unsigned int g_layout_revision = 1;

static constexpr unsigned int MATRIX_MAP_NA = kMatrixMapUnused;
static constexpr unsigned int DEVICE_VIEW_MAX_COLS = 20;
static constexpr float ZONE_STACK_PAD = 1.0f;

static LEDPosition3D MakeLedPosition(RGBControllerInterface* controller, unsigned int zone_idx, unsigned int led_idx, float x, float y, float z)
{
    LEDPosition3D led_pos;
    led_pos.controller = controller;
    led_pos.zone_idx = zone_idx;
    led_pos.led_idx = led_idx;
    led_pos.local_position.x = x;
    led_pos.local_position.y = y;
    led_pos.local_position.z = z;
    led_pos.world_position = led_pos.local_position;
    led_pos.preview_color = LED_PREVIEW_UNSET;
    return led_pos;
}

static Bounds3D LocalBox(const std::vector<LEDPosition3D>& leds)
{
    Bounds3D box;
    for(const LEDPosition3D& led : leds)
    {
        box.Add(led.local_position);
    }
    return box;
}

/** Skip OpenRGB KEY_EN_UNUSED ("") keyboard matrix filler slots. */
static bool ZoneLedIsAssignable(RGBControllerInterface* controller, unsigned int zone_idx, unsigned int led_idx)
{
    if(!controller || zone_idx >= controller->GetZoneCount())
    {
        return false;
    }
    const unsigned int global_led_idx = controller->GetZoneStartIndex(zone_idx) + led_idx;
    if(global_led_idx >= controller->GetLEDCount())
    {
        return false;
    }
    return !controller->GetLEDName(global_led_idx).empty();
}

static unsigned int LinearWrapColumns(unsigned int led_count, int columns)
{
    return std::clamp(std::min(led_count, (unsigned int)std::max(1, columns)), 1u, DEVICE_VIEW_MAX_COLS);
}

static bool ResolveZoneLedIndex(const zone* current_zone, unsigned int map_val, unsigned int* out_led_idx)
{
    if(map_val == MATRIX_MAP_NA)
    {
        return false;
    }

    if(map_val < current_zone->leds_count)
    {
        *out_led_idx = map_val;
        return true;
    }

    if(map_val >= current_zone->start_idx && (map_val - current_zone->start_idx) < current_zone->leds_count)
    {
        *out_led_idx = map_val - current_zone->start_idx;
        return true;
    }

    return false;
}

static void AppendLinearWrappedZone(
    RGBControllerInterface* controller,
    unsigned int zone_idx,
    unsigned int led_count,
    unsigned int segment_start_led,
    float base_y,
    unsigned int wrap_cols,
    MatrixWiringOrder order,
    std::vector<LEDPosition3D>& zone_positions,
    float& zone_max_y)
{
    if(led_count == 0 || wrap_cols == 0)
    {
        return;
    }

    /* Count assignable LEDs first — wiring map uses that span. */
    unsigned int assignable = 0;
    for(unsigned int led_idx = 0; led_idx < led_count; led_idx++)
    {
        if(ZoneLedIsAssignable(controller, zone_idx, segment_start_led + led_idx))
        {
            ++assignable;
        }
    }
    if(assignable == 0)
    {
        return;
    }

    const unsigned int rows = (assignable + wrap_cols - 1) / wrap_cols;
    std::vector<unsigned int> map;
    FillMatrixWiringMap(rows, wrap_cols, assignable, order, map);

    /* Map sequential assignable index → zone LED. */
    std::vector<unsigned int> zone_leds;
    zone_leds.reserve(assignable);
    for(unsigned int led_idx = 0; led_idx < led_count; led_idx++)
    {
        const unsigned int zone_led_idx = segment_start_led + led_idx;
        if(ZoneLedIsAssignable(controller, zone_idx, zone_led_idx))
        {
            zone_leds.push_back(zone_led_idx);
        }
    }

    for(unsigned int y = 0; y < rows; y++)
    {
        for(unsigned int x = 0; x < wrap_cols; x++)
        {
            const unsigned int seq = map[y * wrap_cols + x];
            if(seq == kMatrixMapUnused || seq >= zone_leds.size())
            {
                continue;
            }
            const float fy = base_y + (float)y;
            zone_positions.push_back(MakeLedPosition(controller, zone_idx, zone_leds[seq], (float)x, fy, 0.0f));
            if(fy > zone_max_y)
            {
                zone_max_y = fy;
            }
        }
    }
}

std::vector<LEDPosition3D> ControllerLayout3D::GenerateCustomGridLayout(RGBControllerInterface* controller,
                                                                       int columns,
                                                                       bool center_layout,
                                                                       MatrixWiringOrder linear_order,
                                                                       bool use_openrgb_matrix_maps)
{
    std::vector<LEDPosition3D> positions;
    if(!controller)
    {
        return positions;
    }

    float zone_stack_y = 0.0f;

    for(unsigned int zone_idx = 0; zone_idx < controller->GetZoneCount(); zone_idx++)
    {
        zone current_zone_data = controller->GetZone(zone_idx);
        /* Effects-only zones (ZONE_FLAG_MANUALLY_CONFIGURABLE_SIZE_EFFECTS_ONLY) count as 0 or 1
           LEDs for per-LED control; OpenRGB's GetLEDsInZone() says how many we may address. */
        const unsigned int addressable_leds = controller->GetLEDsInZone(zone_idx);
        if(addressable_leds < current_zone_data.leds_count)
        {
            current_zone_data.leds_count = addressable_leds;
            current_zone_data.segments.clear();
            current_zone_data.matrix_map = matrix_map_type();
        }
        const zone* current_zone = &current_zone_data;
        std::vector<LEDPosition3D> zone_positions;
        float zone_max_y = zone_stack_y;

        if(use_openrgb_matrix_maps
           && current_zone->type == ZONE_TYPE_MATRIX
           && current_zone->matrix_map.map.size() > 0)
        {
            const matrix_map_type* map = &current_zone->matrix_map;
            std::vector<bool> placed(current_zone->leds_count, false);
            std::vector<float> coord_x(current_zone->leds_count, 0.0f);
            std::vector<float> coord_y(current_zone->leds_count, 0.0f);

            for(unsigned int led_x = 0; led_x < map->width; led_x++)
            {
                for(unsigned int led_y = 0; led_y < map->height; led_y++)
                {
                    const unsigned int map_idx = led_y * map->width + led_x;
                    unsigned int zone_led_idx = 0;
                    if(!ResolveZoneLedIndex(current_zone, map->map[map_idx], &zone_led_idx))
                    {
                        continue;
                    }

                    coord_x[zone_led_idx] = (float)led_x;
                    coord_y[zone_led_idx] = zone_stack_y + (float)led_y;
                    placed[zone_led_idx] = true;
                }
            }

            const unsigned int wrap_cols = LinearWrapColumns(current_zone->leds_count, columns);
            const float orphan_y = zone_stack_y + (float)map->height;
            unsigned int orphan_placed = 0;
            for(unsigned int led_idx = 0; led_idx < current_zone->leds_count; led_idx++)
            {
                if(!ZoneLedIsAssignable(controller, zone_idx, led_idx))
                {
                    continue;
                }

                float x;
                float y;
                if(placed[led_idx])
                {
                    x = coord_x[led_idx];
                    y = coord_y[led_idx];
                }
                else
                {
                    x = (float)(orphan_placed % wrap_cols);
                    y = orphan_y + (float)(orphan_placed / wrap_cols);
                    orphan_placed++;
                }

                zone_positions.push_back(MakeLedPosition(controller, zone_idx, led_idx, x, y, 0.0f));
                if(y > zone_max_y)
                {
                    zone_max_y = y;
                }
            }
        }
        else if(current_zone->segments.size() > 0)
        {
            float segment_base_y = 0.0f;
            const unsigned int wrap_cols = LinearWrapColumns(current_zone->leds_count, columns);

            for(std::size_t segment_idx = 0; segment_idx < current_zone->segments.size(); segment_idx++)
            {
                const unsigned int segment_led_count = current_zone->segments[segment_idx].leds_count;
                const unsigned int segment_start_led = current_zone->segments[segment_idx].start_idx;
                AppendLinearWrappedZone(
                    controller,
                    zone_idx,
                    segment_led_count,
                    segment_start_led,
                    zone_stack_y + segment_base_y,
                    wrap_cols,
                    linear_order,
                    zone_positions,
                    zone_max_y);
                segment_base_y += (float)((segment_led_count / wrap_cols) + ((segment_led_count % wrap_cols) > 0 ? 1u : 0u));
            }
        }
        else if(current_zone->type == ZONE_TYPE_SINGLE && current_zone->leds_count <= 1)
        {
            for(unsigned int led_idx = 0; led_idx < current_zone->leds_count; led_idx++)
            {
                if(!ZoneLedIsAssignable(controller, zone_idx, led_idx))
                {
                    continue;
                }
                zone_positions.push_back(MakeLedPosition(controller, zone_idx, led_idx, 0.0f, zone_stack_y, 0.0f));
                zone_max_y = zone_stack_y;
            }
        }
        else
        {
            const unsigned int wrap_cols = LinearWrapColumns(current_zone->leds_count, columns);
            AppendLinearWrappedZone(
                controller,
                zone_idx,
                current_zone->leds_count,
                0,
                zone_stack_y,
                wrap_cols,
                linear_order,
                zone_positions,
                zone_max_y);
        }

        positions.insert(positions.end(), zone_positions.begin(), zone_positions.end());

        if(zone_max_y >= zone_stack_y)
        {
            zone_stack_y = zone_max_y + 1.0f + ZONE_STACK_PAD;
        }
    }

    if(center_layout && !positions.empty())
    {
        const Vector3D center = LocalBox(positions).Centre();
        for(LEDPosition3D& led : positions)
        {
            led.local_position.x -= center.x;
            led.local_position.y -= center.y;
            led.local_position.z -= center.z;
            led.world_position = led.local_position;
        }
    }

    return positions;
}

std::vector<LEDPosition3D> ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(RGBControllerInterface* controller,
                                                                                  float spacing_mm_x,
                                                                                  float spacing_mm_y,
                                                                                  float spacing_mm_z,
                                                                                  float grid_scale_mm)
{
    std::vector<LEDPosition3D> positions = GenerateCustomGridLayout(controller, kDeviceColumns);

    const float scale_x = (spacing_mm_x > 0.001f) ? MMToGridUnits(spacing_mm_x, grid_scale_mm) : 1.0f;
    const float scale_y = (spacing_mm_y > 0.001f) ? MMToGridUnits(spacing_mm_y, grid_scale_mm) : 1.0f;
    const float scale_z = (spacing_mm_z > 0.001f) ? MMToGridUnits(spacing_mm_z, grid_scale_mm) : 1.0f;
    for(LEDPosition3D& led : positions)
    {
        led.local_position.x *= scale_x;
        led.local_position.y *= scale_y;
        led.local_position.z *= scale_z;
        led.world_position = led.local_position;
    }
    return positions;
}

void ControllerLayout3D::CalculateControllerLocalBounds(const ControllerTransform* ctrl,
                                                        Vector3D& min_bounds,
                                                        Vector3D& max_bounds)
{
    if(!ctrl || ctrl->led_positions.empty())
    {
        min_bounds = {-0.5f, -0.5f, -0.5f};
        max_bounds = {0.5f, 0.5f, 0.5f};
        return;
    }

    Bounds3D box = LocalBox(ctrl->led_positions);
    box.WidenFlatSides(0.2f);
    const float padding = 0.1f;
    min_bounds = {box.lo.x - padding, box.lo.y - padding, box.lo.z - padding};
    max_bounds = {box.hi.x + padding, box.hi.y + padding, box.hi.z + padding};
}

static float VectorLength(const Vector3D& v)
{
    return std::sqrt((v.x * v.x) + (v.y * v.y) + (v.z * v.z));
}

static int FindNeighborMappingIndex(const std::vector<GridLEDMapping>& mappings, size_t index, int led_delta)
{
    if(index >= mappings.size())
    {
        return -1;
    }

    const GridLEDMapping& current = mappings[index];
    if(!current.controller)
    {
        return -1;
    }

    if(led_delta < 0 && current.led_idx < static_cast<unsigned int>(-led_delta))
    {
        return -1;
    }

    const unsigned int target_led = static_cast<unsigned int>(static_cast<int>(current.led_idx) + led_delta);
    for(size_t j = 0; j < mappings.size(); ++j)
    {
        if(j == index)
        {
            continue;
        }

        const GridLEDMapping& other = mappings[j];
        if(other.controller == current.controller && other.zone_idx == current.zone_idx && other.led_idx == target_led)
        {
            return static_cast<int>(j);
        }
    }

    return -1;
}

static Vector3D LerpVector3D(const Vector3D& a, const Vector3D& b, float t)
{
    return {
        a.x + ((b.x - a.x) * t),
        a.y + ((b.y - a.y) * t),
        a.z + ((b.z - a.z) * t),
    };
}

static int FindMappingIndexForLedIdx(const std::vector<GridLEDMapping>& mappings, unsigned int led_idx)
{
    for(size_t i = 0; i < mappings.size(); ++i)
    {
        if(mappings[i].led_idx == led_idx)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

static bool BuildOrderedStripPolyline(const ControllerTransform* ctrl_transform,
                                      std::vector<Vector3D>& out_points,
                                      std::vector<size_t>& out_logical_indices)
{
    out_points.clear();
    out_logical_indices.clear();
    if(!ctrl_transform || ctrl_transform->led_positions.empty())
    {
        return false;
    }

    VirtualController3D* layout = ctrl_transform->virtual_controller;
    if(layout && !layout->GetMappings().empty())
    {
        const std::vector<GridLEDMapping>& mappings = layout->GetMappings();
        const int                          start    = FindMappingIndexForLedIdx(mappings, 0);
        if(start >= 0)
        {
            int current = start;
            while(current >= 0)
            {
                const size_t logical_index = static_cast<size_t>(current);
                if(logical_index >= ctrl_transform->led_positions.size())
                {
                    break;
                }

                out_logical_indices.push_back(logical_index);
                out_points.push_back(ctrl_transform->led_positions[logical_index].local_position);
                current = FindNeighborMappingIndex(mappings, logical_index, 1);
            }

            if(out_points.size() >= 2)
            {
                return true;
            }
        }
    }

    for(size_t i = 0; i < ctrl_transform->led_positions.size(); ++i)
    {
        out_logical_indices.push_back(i);
        out_points.push_back(ctrl_transform->led_positions[i].local_position);
    }

    return out_points.size() >= 2;
}

static void BuildStripArcLengths(const std::vector<Vector3D>& points, std::vector<float>& out_arc_lengths)
{
    out_arc_lengths.clear();
    out_arc_lengths.reserve(points.size());
    if(points.empty())
    {
        return;
    }

    out_arc_lengths.push_back(0.0f);
    for(size_t i = 1; i < points.size(); ++i)
    {
        const Vector3D delta = {
            points[i].x - points[i - 1].x,
            points[i].y - points[i - 1].y,
            points[i].z - points[i - 1].z,
        };
        out_arc_lengths.push_back(out_arc_lengths.back() + VectorLength(delta));
    }
}

static Vector3D SampleStripPolyline(const std::vector<Vector3D>& points,
                                    const std::vector<float>& arc_lengths,
                                    float arc_s)
{
    if(points.empty())
    {
        return {0.0f, 0.0f, 0.0f};
    }
    if(points.size() == 1 || arc_s <= arc_lengths.front())
    {
        return points.front();
    }
    if(arc_s >= arc_lengths.back())
    {
        return points.back();
    }

    for(size_t i = 1; i < arc_lengths.size(); ++i)
    {
        if(arc_s <= arc_lengths[i])
        {
            const float segment_length = arc_lengths[i] - arc_lengths[i - 1];
            const float t              = (segment_length > 0.0001f) ? ((arc_s - arc_lengths[i - 1]) / segment_length) : 0.0f;
            return LerpVector3D(points[i - 1], points[i], t);
        }
    }

    return points.back();
}

static float SectionViewportStep(float pitch_in, float pitch_out, int leds_per_cluster)
{
    if(leds_per_cluster <= 1)
    {
        return 0.0f;
    }

    if(pitch_in > 0.0001f && pitch_out > 0.0001f)
    {
        return ((pitch_in + pitch_out) * 0.5f) / static_cast<float>(leds_per_cluster);
    }
    if(pitch_out > 0.0001f)
    {
        return pitch_out / static_cast<float>(leds_per_cluster);
    }
    if(pitch_in > 0.0001f)
    {
        return pitch_in / static_cast<float>(leds_per_cluster);
    }

    return 0.0f;
}

void ControllerLayout3D::BuildViewportStripDrawSamples(const ControllerTransform* ctrl_transform,
                                                       std::vector<ViewportStripDrawSample>& out_samples)
{
    out_samples.clear();
    if(!ctrl_transform || ctrl_transform->led_positions.empty())
    {
        return;
    }

    const size_t led_count = ctrl_transform->led_positions.size();
    VirtualController3D* layout = ctrl_transform->virtual_controller;
    const int            leds_per_cluster =
        layout ? std::max(1, layout->GetLedsPerCluster()) : 1;

    if(leds_per_cluster <= 1)
    {
        out_samples.reserve(led_count);
        for(size_t i = 0; i < led_count; ++i)
        {
            out_samples.push_back({ctrl_transform->led_positions[i].local_position, i});
        }
        return;
    }

    std::vector<Vector3D> strip_points;
    std::vector<size_t>   strip_logical_indices;
    if(!BuildOrderedStripPolyline(ctrl_transform, strip_points, strip_logical_indices))
    {
        for(size_t i = 0; i < led_count; ++i)
        {
            out_samples.push_back({ctrl_transform->led_positions[i].local_position, i});
        }
        return;
    }

    std::vector<float> arc_lengths;
    BuildStripArcLengths(strip_points, arc_lengths);
    const float total_length = arc_lengths.back();
    const size_t strip_count = strip_points.size();

    struct PendingSample
    {
        float  arc_s;
        size_t logical_index;
        bool   is_center;
    };

    std::vector<PendingSample> pending;
    pending.reserve(strip_count * static_cast<size_t>(leds_per_cluster));

    for(size_t strip_i = 0; strip_i < strip_count; ++strip_i)
    {
        const float pitch_in  = (strip_i > 0) ? (arc_lengths[strip_i] - arc_lengths[strip_i - 1]) : 0.0f;
        const float pitch_out = (strip_i + 1 < strip_count) ? (arc_lengths[strip_i + 1] - arc_lengths[strip_i]) : 0.0f;
        const float step      = SectionViewportStep(pitch_in, pitch_out, leds_per_cluster);
        const float center_s  = arc_lengths[strip_i];
        const size_t logical_index = strip_logical_indices[strip_i];

        if(step <= 0.0001f)
        {
            pending.push_back({center_s, logical_index, true});
            continue;
        }

        if(strip_i == 0)
        {
            for(int k = 0; k < leds_per_cluster; ++k)
            {
                pending.push_back({std::clamp(center_s + (static_cast<float>(k) * step), 0.0f, total_length),
                                   logical_index,
                                   k == 0});
            }
            continue;
        }

        if(strip_i + 1 == strip_count)
        {
            for(int k = 0; k < leds_per_cluster; ++k)
            {
                const float back_offset = static_cast<float>(leds_per_cluster - 1 - k) * step;
                pending.push_back({std::clamp(center_s - back_offset, 0.0f, total_length),
                                   logical_index,
                                   k == (leds_per_cluster - 1)});
            }
            continue;
        }

        pending.push_back({std::clamp(center_s - step, 0.0f, total_length), logical_index, false});
        pending.push_back({center_s, logical_index, true});
        pending.push_back({std::clamp(center_s + step, 0.0f, total_length), logical_index, false});
    }

    std::sort(pending.begin(), pending.end(), [](const PendingSample& a, const PendingSample& b) {
        return a.arc_s < b.arc_s;
    });

    constexpr float kArcDedupeEpsilon = 0.0015f;
    std::vector<PendingSample> merged;
    merged.reserve(pending.size());
    for(const PendingSample& sample : pending)
    {
        if(merged.empty() || (sample.arc_s - merged.back().arc_s) > kArcDedupeEpsilon)
        {
            merged.push_back(sample);
            continue;
        }

        if(sample.is_center && !merged.back().is_center)
        {
            merged.back() = sample;
        }
    }

    out_samples.reserve(merged.size());
    for(const PendingSample& sample : merged)
    {
        out_samples.push_back(
            {SampleStripPolyline(strip_points, arc_lengths, sample.arc_s), sample.logical_index});
    }
}

Vector3D ControllerLayout3D::GetLedLocalCenter(const ControllerTransform* ctrl_transform)
{
    if(!ctrl_transform || ctrl_transform->led_positions.empty())
    {
        return {0.0f, 0.0f, 0.0f};
    }

    return LocalBox(ctrl_transform->led_positions).Centre();
}

Vector3D ControllerLayout3D::GetControllerCenterWorld(const ControllerTransform* ctrl_transform)
{
    if(!ctrl_transform)
    {
        return {0.0f, 0.0f, 0.0f};
    }

    /* Pivot matches UpdateWorldPositions: LED cloud is centered on transform.position. */
    return ctrl_transform->transform.position;
}

static float UsualGap(const std::vector<LEDPosition3D>& lights)
{
    constexpr std::size_t kMostLooked = 48;
    constexpr float kSamePlace = 1e-6f;
    std::vector<float> gaps;
    for(std::size_t i = 0; i < lights.size(); i += lights.size() / kMostLooked + 1)
    {
        const Vector3D& at = lights[i].world_position;
        float nearest = std::numeric_limits<float>::max();
        for(const LEDPosition3D& other : lights)
        {
            const float dx = other.world_position.x - at.x;
            const float dy = other.world_position.y - at.y;
            const float dz = other.world_position.z - at.z;
            const float away = dx * dx + dy * dy + dz * dz;
            nearest = away > kSamePlace ? std::min(nearest, away) : nearest;
        }
        if(nearest < std::numeric_limits<float>::max())
        {
            gaps.push_back(nearest);
        }
    }
    if(gaps.empty())
    {
        return 0.0f;
    }
    const std::vector<float>::iterator middle = gaps.begin() + (std::ptrdiff_t)(gaps.size() / 2);
    std::nth_element(gaps.begin(), middle, gaps.end());
    return std::sqrt(*middle);
}

void ControllerLayout3D::UpdateWorldPositions(ControllerTransform* ctrl_transform)
{
    if(!ctrl_transform)
    {
        return;
    }

    const Vector3D local_center = GetLedLocalCenter(ctrl_transform);

    float rotation_matrix[9];
    Geometry3D::ComputeRotationMatrix(ctrl_transform->transform.rotation, rotation_matrix);

    for(unsigned int i = 0; i < ctrl_transform->led_positions.size(); i++)
    {
        LEDPosition3D* led_pos = &ctrl_transform->led_positions[i];
        Vector3D local = {
            led_pos->local_position.x - local_center.x,
            led_pos->local_position.y - local_center.y,
            led_pos->local_position.z - local_center.z
        };
        Vector3D scaled_local = {
            local.x * ctrl_transform->transform.scale.x,
            local.y * ctrl_transform->transform.scale.y,
            local.z * ctrl_transform->transform.scale.z
        };

        Vector3D rotated = Geometry3D::RotateVector(scaled_local, rotation_matrix);

        led_pos->world_position.x = rotated.x + ctrl_transform->transform.position.x;
        led_pos->world_position.y = rotated.y + ctrl_transform->transform.position.y;
        led_pos->world_position.z = rotated.z + ctrl_transform->transform.position.z;
    }

    ctrl_transform->light_gap = UsualGap(ctrl_transform->led_positions);
    ctrl_transform->world_positions_dirty = false;
    ctrl_transform->world_positions_from = ctrl_transform->transform;
    ctrl_transform->world_positions_led_count = ctrl_transform->led_positions.size();
    ctrl_transform->world_positions_valid = true;
    ++g_layout_revision;
}

void ControllerLayout3D::EnsureWorldPositions(ControllerTransform* ctrl_transform)
{
    if(!ctrl_transform)
    {
        return;
    }
    if(ctrl_transform->world_positions_dirty
       || !ctrl_transform->world_positions_valid
       || ctrl_transform->world_positions_led_count != ctrl_transform->led_positions.size()
       || std::memcmp(&ctrl_transform->world_positions_from, &ctrl_transform->transform, sizeof(Transform3D)) != 0)
    {
        UpdateWorldPositions(ctrl_transform);
    }
}

unsigned int ControllerLayout3D::LayoutRevision()
{
    return g_layout_revision;
}

void ControllerLayout3D::MarkWorldPositionsDirty(ControllerTransform* ctrl_transform)
{
    if(!ctrl_transform)
    {
        return;
    }

    ctrl_transform->world_positions_dirty = true;
    SpatialLightingSceneProvider::instance()->SceneChanged();
}
