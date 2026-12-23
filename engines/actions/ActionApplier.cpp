// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionApplier.h"
#include "ActionField.h"
#include "ActionMedia.h"
#include "ActionScript.h"
#include "ActionApplierDetail.h"
#include "PluginLog.h"
#include "ZoneManager3D.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialEffect3D.h"
#include "gpu/EffectGpu.h"
#include "EffectInstance3D.h"
#include "DeviceLedSender.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>

namespace Action
{


static std::int64_t SteadyNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

/* Frame bookkeeping. A plain ApplyPackFrame is its own frame; inside
   Begin/EndCompositeFrame all packs share one frame (cleared once, flushed once). */
static unsigned int g_frame_id = 0;
static bool g_composite_active = false;
/* Every pack of a composite frame goes to the GPU together (see FrameScope). */
static std::optional<EffectGpu::FrameScope> g_composite_gpu;
static bool g_composite_force_hw = false;
static std::unordered_set<RGBControllerInterface*> g_composite_touched;
static int g_trail_clock_ms = 0;

static PostPaintHook g_post_paint_hook;

static void RunPostPaintHook(std::unordered_set<RGBControllerInterface*>& touched)
{
    if(g_post_paint_hook)
    {
        g_post_paint_hook(touched);
    }
}

/* The frame goes to each device's sender thread (DeviceLedSender), the same path as the effect
   loop: a busy device never holds up the window thread, unchanged LEDs are skipped, and each
   device is paced by how fast it takes frames. */
static void FlushControllers(const std::unordered_set<RGBControllerInterface*>& touched, bool /*force*/)
{
    for(RGBControllerInterface* c : touched)
    {
        if(c)
        {
            DeviceLedSender::Flush(c);
        }
    }
}


void SetPostPaintHook(PostPaintHook hook)
{
    g_post_paint_hook = std::move(hook);
}

int MeasureTickMs(std::int64_t* last_tick_ms)
{
    const std::int64_t now = SteadyNowMs();
    int dt = kPlaybackTickMs;
    if(last_tick_ms && *last_tick_ms > 0)
    {
        const std::int64_t gap = now - *last_tick_ms;
        dt = (gap >= 0 && gap <= 250) ? (int)gap : kPlaybackTickMs;
    }
    if(last_tick_ms)
    {
        *last_tick_ms = now;
    }
    return dt;
}

void BeginCompositeFrame()
{
    if(!g_composite_gpu)
    {
        g_composite_gpu.emplace();
    }
    ++g_frame_id;
    g_composite_active = true;
    g_composite_force_hw = false;
    g_composite_touched.clear();
    g_trail_clock_ms = (int)(SteadyNowMs() & 0x3FFFFFFF);
}

void EndCompositeFrame(bool force_hw_update)
{
    if(!g_composite_active)
    {
        return;
    }
    g_composite_active = false;
    g_composite_touched.erase(nullptr);
    RunPostPaintHook(g_composite_touched);
    FlushControllers(g_composite_touched, force_hw_update || g_composite_force_hw);
    g_composite_touched.clear();
    g_composite_gpu.reset();
}

namespace applier_detail
{

int TrailClockMs()
{
    return g_trail_clock_ms;
}

void ApplyToControllerAll(RGBControllerInterface* c, RGBColor color, std::unordered_set<RGBControllerInterface*>* touched)
{
    if(!c)
    {
        return;
    }
    const unsigned int led_count = c->GetLEDCount();
    for(unsigned int i = 0; i < led_count; i++)
    {
        DeviceLedSender::Set(c, i, color);
    }
    touched->insert(c);
}

void ApplyToZone(RGBControllerInterface* c, int zone, RGBColor color, std::unordered_set<RGBControllerInterface*>* touched)
{
    unsigned int start = 0;
    unsigned int count = 0;
    if(!c || zone < 0 || !DeviceLedSender::ZoneRange(c, (unsigned int)zone, &start, &count))
    {
        return;
    }
    for(unsigned int i = 0; i < count; i++)
    {
        DeviceLedSender::Set(c, start + i, color);
    }
    touched->insert(c);
}

void ApplyToLeds(RGBControllerInterface* c, const std::vector<int>& indices, RGBColor color,
                 std::unordered_set<RGBControllerInterface*>* touched)
{
    if(!c)
    {
        return;
    }
    const unsigned int led_count = c->GetLEDCount();
    bool any = false;
    for(int idx : indices)
    {
        if(idx < 0 || (unsigned int)idx >= led_count)
        {
            continue;
        }
        DeviceLedSender::Set(c, (unsigned int)idx, color);
        any = true;
    }
    if(any)
    {
        touched->insert(c);
    }
}

} // namespace applier_detail

void PrepareControllersForPreview(const std::vector<RGBControllerInterface*>& controllers)
{
    for(RGBControllerInterface* c : controllers)
    {
        if(!c)
        {
            continue;
        }
        try
        {
            c->SetCustomMode();
        }
        catch(const std::exception& ex)
        {
            LOG_WARNING("[3DSpatial] Action preview: could not switch a device to direct mode: %s", ex.what());
        }
        catch(...)
        {
            LOG_WARNING("[3DSpatial] Action preview: could not switch a device to direct mode");
        }
    }
}

ApplyStats ApplyPackFrame(const Pack& pack,
                          int local_ms,
                          const std::vector<RGBControllerInterface*>& controllers,
                          std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                          bool force_hw_update,
                          ZoneManager3D* zone_manager)
{
    return ApplyPackFrame(pack, local_ms, controllers, transforms, force_hw_update, zone_manager, nullptr);
}

namespace
{

bool LayerZoneIncludesTransform(int layer_zone_index,
                                int transform_index,
                                ZoneManager3D* zone_manager)
{
    if(layer_zone_index == -1)
    {
        return true;
    }
    if(layer_zone_index <= -1000)
    {
        return transform_index == -(layer_zone_index + 1000);
    }
    if(zone_manager && layer_zone_index >= 0)
    {
        if(Zone3D* zone = zone_manager->GetZone(layer_zone_index))
        {
            return zone->ContainsController(transform_index);
        }
        return false;
    }
    return true;
}

} // namespace

ApplyStats ApplyPackFrame(const Pack& pack,
                          int local_ms,
                          const std::vector<RGBControllerInterface*>& controllers,
                          std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                          bool force_hw_update,
                          ZoneManager3D* zone_manager,
                          const ApplySpatialContext* spatial,
                          std::vector<GpuRoomGridOverlayLayer>* overlay_out)
{
    ApplyStats stats;
    /* OpenRGB is rescanning devices: they may be freed, so this frame touches none of them. */
    if(DeviceLedSender::IsPaused())
    {
        return stats;
    }
    EffectGpu::FrameScope gpu_frame;
    std::unordered_set<RGBControllerInterface*> touched;
    const bool use_transforms = transforms && !transforms->empty();
    const RGBColor off = ToRGBColor(0, 0, 0);
    const int layer_zone = spatial ? spatial->layer_zone_index : -1;
    static std::uint64_t s_field_sequence = 0;
    const std::uint64_t field_sequence = ++s_field_sequence;
    /* A lone pack is a frame of its own; inside a composite frame the first pack to
       reach an LED clears it and later packs blend over what is there. */
    const bool first_in_frame = !g_composite_active || g_composite_touched.empty();
    if(!g_composite_active)
    {
        ++g_frame_id;
        g_trail_clock_ms = (int)(SteadyNowMs() & 0x3FFFFFFF);
    }

    if(use_transforms)
    {
        for(int ti = 0; ti < (int)transforms->size(); ++ti)
        {
            ControllerTransform* transform = (*transforms)[(size_t)ti].get();
            if(!transform || transform->hidden_by_virtual || !PackIncludesTransform(pack, transform))
            {
                continue;
            }
            if(!LayerZoneIncludesTransform(layer_zone, ti, zone_manager))
            {
                continue;
            }
            for(LEDPosition3D& led : transform->led_positions)
            {
                if(led.frame_stamp != g_frame_id)
                {
                    led.preview_color = off;
                    led.frame_stamp = g_frame_id;
                }
            }
        }
    }
    else if(first_in_frame)
    {
        for(RGBControllerInterface* c : controllers)
        {
            if(applier_detail::PackIncludesController(pack, c))
            {
                applier_detail::ApplyToControllerAll(c, off, &touched);
            }
        }
    }

    /* Room FX tracks paint after every other track, so they sit over the whole show. */
    std::vector<const Track*> track_order;
    track_order.reserve(pack.tracks.size());
    for(int pass = 0; pass < 2; ++pass)
    {
        for(const Track& t : pack.tracks)
        {
            if(t.target.room_fx == (pass == 1))
            {
                track_order.push_back(&t);
            }
        }
    }
    /* Every clip that plays now, asked of the GPU together and painted after that, in this order: each
       one blends over the ones before it. */
    struct Playing
    {
        applier_detail::ClipBatch batch;
        const Track* track;
    };
    std::vector<Playing> batches;
    std::deque<Clip> moving;
    static std::vector<std::unique_ptr<EffectGpu::Output>> outputs;
    for(const Track* track_ptr : track_order)
    {
        const Track& track = *track_ptr;
        if(use_transforms)
        {
            /* Muted lanes (or lanes outside a solo) skip. */
            const int lanes = TrackLayerCount(track);
            for(int lane = 0; lane < lanes; ++lane)
            {
                if(!TrackLayerAudible(track, lane))
                {
                    continue;
                }
                const Clip* top = FindActiveClipOnLayer(track, local_ms, lane);
                if(!top)
                {
                    continue;
                }
                /* Motion keys: play a copy with this moment's centre, size and axis. */
                if(!top->motion.empty())
                {
                    moving.push_back(*top);
                    ApplyClipMotion(&moving.back(), local_ms);
                    top = &moving.back();
                }
                applier_detail::SampleBounds shared_bounds;
                applier_detail::SeqAxesMap seq_map;
                const bool want_room_box = ClipUsesRoomBoxBounds(*top);
                const bool want_track_union = ClipUsesTrackWorldUnion(*top);
                const bool want_sequence = ClipUsesSequenceAxis(*top);
                if(want_track_union)
                {
                    std::vector<std::pair<ControllerTransform*, LEDPosition3D*>> ordered;
                    applier_detail::BuildOrderedSequenceLeds(pack, track, transforms, zone_manager, &ordered);
                    for(const std::pair<ControllerTransform*, LEDPosition3D*>& pair : ordered)
                    {
                        if(pair.second)
                        {
                            applier_detail::ExpandBounds(&shared_bounds, pair.second->world_position);
                        }
                    }
                }
                const std::string effect_id = script::FileId(*top);
                /* A clip on its own lights (a scene zone, a device in room frame) is centred
                   on those lights: origin, offsets and size resolve against their box, so a
                   pulse on a "PC case" zone grows from the middle of the case. Reference
                   points still win when one is picked. */
                ApplySpatialContext row_ctx;
                const ApplySpatialContext* origin_ctx = spatial;
                if(want_track_union && shared_bounds.valid)
                {
                    if(spatial)
                    {
                        row_ctx = *spatial;
                    }
                    row_ctx.has_world_bounds = true;
                    row_ctx.has_room_grid = false;
                    row_ctx.min_x = shared_bounds.min_x;
                    row_ctx.max_x = shared_bounds.max_x;
                    row_ctx.min_y = shared_bounds.min_y;
                    row_ctx.max_y = shared_bounds.max_y;
                    row_ctx.min_z = shared_bounds.min_z;
                    row_ctx.max_z = shared_bounds.max_z;
                    origin_ctx = &row_ctx;
                }
                BindClipOrigin(*top, origin_ctx);
                if(ActionField* const field = FieldForEffect(effect_id))
                {
                    field->PrepareForClip(*top, local_ms);
                }
                if(IsMediaClip(*top))
                {
                    PrepareMediaForClip(*top, local_ms, field_sequence);
                }
                if(want_room_box)
                {
                    if(!spatial || !spatial->has_world_bounds)
                    {
                        continue;
                    }
                    shared_bounds.min_x = spatial->min_x;
                    shared_bounds.max_x = spatial->max_x;
                    shared_bounds.min_y = spatial->min_y;
                    shared_bounds.max_y = spatial->max_y;
                    shared_bounds.min_z = spatial->min_z;
                    shared_bounds.max_z = spatial->max_z;
                    shared_bounds.valid = true;
                    shared_bounds.room_ctx = spatial;
                }
                if(want_sequence)
                {
                    std::vector<std::pair<ControllerTransform*, LEDPosition3D*>> ordered;
                    applier_detail::BuildOrderedSequenceLeds(pack, track, transforms, zone_manager, &ordered);
                    // Sequence march must match the zone filter used when painting, or visible
                    // LEDs get the wrong slice of the 0..1 wipe.
                    if(layer_zone != -1)
                    {
                        std::vector<std::pair<ControllerTransform*, LEDPosition3D*>> filtered;
                        filtered.reserve(ordered.size());
                        for(const std::pair<ControllerTransform*, LEDPosition3D*>& pair : ordered)
                        {
                            int ti = -1;
                            for(int i = 0; i < (int)transforms->size(); ++i)
                            {
                                if((*transforms)[(size_t)i].get() == pair.first)
                                {
                                    ti = i;
                                    break;
                                }
                            }
                            if(LayerZoneIncludesTransform(layer_zone, ti, zone_manager))
                            {
                                filtered.push_back(pair);
                            }
                        }
                        ordered.swap(filtered);
                    }
                    applier_detail::BuildSequenceAxesMap(ordered, &seq_map);
                }

                applier_detail::ClipBatch batch(*top, local_ms);
                for(int ti = 0; ti < (int)transforms->size(); ++ti)
                {
                    ControllerTransform* transform = (*transforms)[(size_t)ti].get();
                    if(LayerZoneIncludesTransform(layer_zone, ti, zone_manager)
                       && TrackAppliesToTransform(pack, track, transform, ti, zone_manager))
                    {
                        const applier_detail::SeqAxesMap::const_iterator axes = seq_map.find(transform);
                        batch.AddDevice(transform, track.target, shared_bounds.valid ? &shared_bounds : nullptr,
                                        axes != seq_map.end() ? &axes->second : nullptr);
                    }
                }
                if(overlay_out && spatial)
                {
                    batch.AddRoom(*spatial);
                }
                if(outputs.size() <= batches.size())
                {
                    outputs.push_back(std::make_unique<EffectGpu::Output>());
                }
                batch.Ask(*outputs[batches.size()]);
                batches.push_back({std::move(batch), track_ptr});
            }
            continue;
        }

        RGBColor color = ToRGBColor(0, 0, 0);
        float intensity = 0.0f;
        if(!EvaluateTrackColor(track, local_ms, &color, &intensity))
        {
            continue;
        }
        ++stats.tracks_applied;

        switch(track.target.kind)
        {
            case TargetKind::All:
                for(RGBControllerInterface* c : controllers)
                {
                    if(applier_detail::PackIncludesController(pack, c))
                    {
                        applier_detail::ApplyToControllerAll(c, color, &touched);
                    }
                }
                break;
            case TargetKind::Device:
                for(RGBControllerInterface* c : controllers)
                {
                    if(applier_detail::PackIncludesController(pack, c)
                       && ControllerMatchesDevice(c, track.target.device_name))
                    {
                        applier_detail::ApplyToControllerAll(c, color, &touched);
                    }
                }
                break;
            case TargetKind::Zone:
                for(RGBControllerInterface* c : controllers)
                {
                    if(!applier_detail::PackIncludesController(pack, c)
                       || !ControllerMatchesDevice(c, track.target.device_name))
                    {
                        continue;
                    }
                    const int zone = FindZoneIndex(c, track.target.zone_name);
                    if(zone >= 0)
                    {
                        applier_detail::ApplyToZone(c, zone, color, &touched);
                    }
                    else if(track.target.zone_name.empty())
                    {
                        applier_detail::ApplyToControllerAll(c, color, &touched);
                    }
                }
                break;
            case TargetKind::Leds:
                for(RGBControllerInterface* c : controllers)
                {
                    if(!applier_detail::PackIncludesController(pack, c)
                       || !ControllerMatchesDevice(c, track.target.device_name))
                    {
                        continue;
                    }
                    applier_detail::ApplyToLeds(c, track.target.led_indices, color, &touched);
                }
                break;
            case TargetKind::SceneZone:
                break;
            default:
            {
                const TargetKind unused = track.target.kind;
                (void)unused;
                break;
            }
        }
    }

    std::vector<float> room_mix;
    const Track* last_painted = nullptr;
    for(Playing& playing : batches)
    {
        const int painted = playing.batch.Paint(&touched, overlay_out ? &room_mix : nullptr);
        stats.viewport_leds_painted += painted;
        if(painted > 0 && last_painted != playing.track)
        {
            last_painted = playing.track;
            ++stats.tracks_applied;
        }
    }

    if(use_transforms)
    {
        for(int ti = 0; ti < (int)transforms->size(); ++ti)
        {
            ControllerTransform* transform = (*transforms)[(size_t)ti].get();
            if(!transform || transform->hidden_by_virtual || !PackIncludesTransform(pack, transform))
            {
                continue;
            }
            if(!LayerZoneIncludesTransform(layer_zone, ti, zone_manager))
            {
                continue;
            }
            for(LEDPosition3D& led : transform->led_positions)
            {
                /* Afterglow from trail clips sits under this frame's colour (brightest wins). */
                const RGBColor glow = applier_detail::TrailGlowAt(led, g_trail_clock_ms);
                if(glow != off)
                {
                    const RGBColor lit = ToRGBColor(std::max(RGBGetRValue(led.preview_color), RGBGetRValue(glow)),
                                                    std::max(RGBGetGValue(led.preview_color), RGBGetGValue(glow)),
                                                    std::max(RGBGetBValue(led.preview_color), RGBGetBValue(glow)));
                    if(lit != led.preview_color)
                    {
                        led.preview_color = lit;
                        applier_detail::ApplyColorToMappedLed(led, transform->controller, lit, &touched);
                    }
                    continue;
                }
                if(led.preview_color != off)
                {
                    continue;
                }
                applier_detail::ApplyColorToMappedLed(led, transform->controller, off, &touched);
            }
        }
    }

    if(overlay_out && spatial)
    {
        applier_detail::AppendRoomOverlay(room_mix, *spatial, overlay_out);
    }

    stats.controllers_touched = (int)touched.size();
    if(g_composite_active)
    {
        /* Flushed once in EndCompositeFrame, after every pack has painted. */
        g_composite_touched.insert(touched.begin(), touched.end());
        g_composite_force_hw = g_composite_force_hw || force_hw_update;
        if(g_composite_touched.empty())
        {
            g_composite_touched.insert(nullptr); /* mark "a pack ran" for first_in_frame */
        }
    }
    else
    {
        RunPostPaintHook(touched);
        FlushControllers(touched, force_hw_update);
    }
    return stats;
}


} // namespace Action
