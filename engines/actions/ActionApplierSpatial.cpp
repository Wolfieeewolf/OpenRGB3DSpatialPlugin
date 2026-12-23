// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionApplier.h"
#include "DeviceLedSender.h"
#include "ActionScript.h"
#include "ActionApplierDetail.h"
#include "ActionColorMath.h"
#include "ActionField.h"
#include "ActionMedia.h"
#include "ControllerLayout3D.h"
#include "EffectInstance3D.h"
#include "Geometry3DUtils.h"
#include "SpatialEffect3D.h"
#include "ZoneManager3D.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Action
{

/* ---- Room-grid field mapping (same contract as stack effects) ---------------------- */

static bool ClipIsFieldClip(const Clip& clip)
{
    return FieldForEffect(script::FileId(clip)) != nullptr;
}

bool ClipFieldUsesRoomGrid(const Clip& clip, const ApplySpatialContext* ctx)
{
    return ctx && ctx->has_room_grid && ClipUsesRoomBoxBounds(clip)
        && !ClipUsesSequenceAxis(clip) && clip.axis_space != AxisSpace::Device
        && ClipIsFieldClip(clip);
}

Vector3D ResolveClipOriginGrid(const Clip& clip, const ApplySpatialContext& ctx)
{
    Vector3D origin{ctx.anchor_x, ctx.anchor_y, ctx.anchor_z};
    if(!clip.origin_ref.empty())
    {
        for(const NamedWorldPoint& p : ctx.reference_points)
        {
            if(p.name == clip.origin_ref)
            {
                origin = Vector3D{p.x, p.y, p.z};
                break;
            }
        }
    }
    /* Offset = percent of half room per axis, as effect_offset_* in GetEffectOriginGrid. */
    origin.x += (std::clamp(clip.origin_offset_x, -100.0f, 100.0f) / 100.0f) * 0.5f * (ctx.grid_max_x - ctx.grid_min_x);
    origin.y += (std::clamp(clip.origin_offset_y, -100.0f, 100.0f) / 100.0f) * 0.5f * (ctx.grid_max_y - ctx.grid_min_y);
    origin.z += (std::clamp(clip.origin_offset_z, -100.0f, 100.0f) / 100.0f) * 0.5f * (ctx.grid_max_z - ctx.grid_min_z);
    return origin;
}

bool RoomGridFieldUv(const Clip& clip,
                     const ApplySpatialContext& ctx,
                     const Vector3D& clip_origin,
                     const Vector3D& room_position,
                     float* u, float* v, float* w)
{
    const GridContext3D grid(ctx.grid_min_x, ctx.grid_max_x,
                             ctx.grid_min_y, ctx.grid_max_y,
                             ctx.grid_min_z, ctx.grid_max_z);
    /* Clip size plays the role of Scale (occupancy), same clamp as ResolveClipOrigin01. */
    const float scale = std::clamp(clip.effect_size, 0.05f, 2.0f);
    return SampleGpuVolumeOriginLocal01(room_position.x, room_position.y, room_position.z,
                                        grid, clip_origin, scale, u, v, w);
}

void BindClipOrigin(const Clip& clip, const ApplySpatialContext* ctx)
{
    ClipOrigin01 origin;
    if(ctx && ctx->has_world_bounds)
    {
        origin = ResolveClipOrigin01(clip,
                                     ctx->min_x, ctx->max_x,
                                     ctx->min_y, ctx->max_y,
                                     ctx->min_z, ctx->max_z,
                                     ctx->reference_points);
    }
    else
    {
        origin = ResolveClipOrigin01(clip, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, {});
    }
    SetActiveClipOrigin01(origin);

    /* Room-grid field clips already sample origin-local UV (anchor = 0.5, size in the
       half-extents), so the field samplers must not shift or rescale again. */
    ClipOrigin01 field = origin;
    if(ClipFieldUsesRoomGrid(clip, ctx))
    {
        field.ox = field.oy = field.oz = 0.5f;
        field.size = 1.0f;
    }
    SetFieldOrigin01(field);
}

namespace applier_detail
{

void ApplyColorToMappedLed(const LEDPosition3D& led,
                           RGBControllerInterface* fallback_controller,
                           RGBColor color,
                           std::unordered_set<RGBControllerInterface*>* touched)
{
    RGBControllerInterface* mapping = led.controller ? led.controller : fallback_controller;
    if(!mapping || !touched)
    {
        return;
    }
    unsigned int global_idx = 0;
    if(!TryGetGlobalLedIndex(mapping, led.zone_idx, led.led_idx, &global_idx))
    {
        return;
    }
    DeviceLedSender::Set(mapping, global_idx, color);
    touched->insert(mapping);
}


static RGBColor ScaleColor(RGBColor c, float k)
{
    k = std::clamp(k, 0.0f, 1.0f);
    return ToRGBColor((int)std::lround(RGBGetRValue(c) * k),
                      (int)std::lround(RGBGetGValue(c) * k),
                      (int)std::lround(RGBGetBValue(c) * k));
}

static RGBColor MaxColor(RGBColor a, RGBColor b)
{
    return ToRGBColor(std::max(RGBGetRValue(a), RGBGetRValue(b)),
                      std::max(RGBGetGValue(a), RGBGetGValue(b)),
                      std::max(RGBGetBValue(a), RGBGetBValue(b)));
}


RGBColor TrailGlowAt(LEDPosition3D& led, int now_ms)
{
    if(led.trail_ms <= 0)
    {
        return ToRGBColor(0, 0, 0);
    }
    const int age = now_ms - led.trail_start_ms;
    /* Fully faded (or a clock reset): drop the trail. */
    if(age < 0 || age >= led.trail_ms)
    {
        led.trail_ms = 0;
        led.trail_color = ToRGBColor(0, 0, 0);
        return led.trail_color;
    }
    /* Squared falloff: bright right behind the head, a long soft tail. */
    const float k = 1.0f - (float)age / (float)led.trail_ms;
    return ScaleColor(led.trail_color, k * k);
}

void PaintClipLed(LEDPosition3D& led,
                  RGBControllerInterface* fallback_controller,
                  const Clip& clip,
                  float r,
                  float g,
                  float b,
                  int now_ms,
                  std::unordered_set<RGBControllerInterface*>* touched)
{
    namespace cm = colormath;
    const float tr = cm::SrgbToLinear(r);
    const float tg = cm::SrgbToLinear(g);
    const float tb = cm::SrgbToLinear(b);
    if(clip.trail_ms > 0)
    {
        /* Keep whichever is brighter: the fading tail or this frame's colour. */
        const RGBColor now = ToRGBColor(cm::LinearToSrgb8(tr), cm::LinearToSrgb8(tg), cm::LinearToSrgb8(tb));
        led.trail_color = MaxColor(TrailGlowAt(led, now_ms), now);
        led.trail_start_ms = now_ms;
        led.trail_ms = std::clamp(clip.trail_ms, 1, kMaxTrailMs);
    }
    /* What is under this layer, in linear light. The float mix is trusted only while it is
       this frame's and still matches the LED (anything else that wrote the LED wins). */
    const int pr = RGBGetRValue(led.preview_color);
    const int pg = RGBGetGValue(led.preview_color);
    const int pb = RGBGetBValue(led.preview_color);
    if(led.mix_stamp != led.frame_stamp
       || cm::LinearToSrgb8(led.mix_r) != pr
       || cm::LinearToSrgb8(led.mix_g) != pg
       || cm::LinearToSrgb8(led.mix_b) != pb)
    {
        led.mix_r = cm::Srgb8ToLinear(pr);
        led.mix_g = cm::Srgb8ToLinear(pg);
        led.mix_b = cm::Srgb8ToLinear(pb);
    }
    const int mode = (int)clip.blend;
    led.mix_r = cm::Blend(mode, led.mix_r, tr);
    led.mix_g = cm::Blend(mode, led.mix_g, tg);
    led.mix_b = cm::Blend(mode, led.mix_b, tb);
    led.mix_stamp = led.frame_stamp;
    const RGBColor out = ToRGBColor(cm::LinearToSrgb8(led.mix_r),
                                    cm::LinearToSrgb8(led.mix_g),
                                    cm::LinearToSrgb8(led.mix_b));
    led.preview_color = out;
    ApplyColorToMappedLed(led, fallback_controller, out, touched);
}

void ExpandBounds(SampleBounds* b, const Vector3D& p)
{
    if(!b)
    {
        return;
    }
    if(!b->valid)
    {
        b->min_x = b->max_x = p.x;
        b->min_y = b->max_y = p.y;
        b->min_z = b->max_z = p.z;
        b->valid = true;
        return;
    }
    b->min_x = std::min(b->min_x, p.x); b->max_x = std::max(b->max_x, p.x);
    b->min_y = std::min(b->min_y, p.y); b->max_y = std::max(b->max_y, p.y);
    b->min_z = std::min(b->min_z, p.z); b->max_z = std::max(b->max_z, p.z);
}

Vector3D PlaceInBox(const Vector3D& p, const SampleBounds& box)
{
    const float span_x = box.max_x - box.min_x;
    const float span_y = box.max_y - box.min_y;
    const float span_z = box.max_z - box.min_z;
    const float flat = std::max(1e-5f, std::sqrt(span_x * span_x + span_y * span_y + span_z * span_z)) * 0.02f;
    const auto place = [flat](float v, float low, float span) -> float {
        return span <= flat ? 0.5f : std::clamp((v - low) / span, 0.0f, 1.0f);
    };
    return Vector3D{place(p.x, box.min_x, span_x), place(p.y, box.min_y, span_y), place(p.z, box.min_z, span_z)};
}

void AppendMatchingLeds(ControllerTransform* transform,
                        const Target& target,
                        std::vector<std::pair<ControllerTransform*, LEDPosition3D*>>* out)
{
    if(!transform || !out)
    {
        return;
    }
    for(LEDPosition3D& led : transform->led_positions)
    {
        if(LedMatchesTarget(led, transform->controller, target))
        {
            out->push_back({transform, &led});
        }
    }
}

void BuildOrderedSequenceLeds(const Pack& pack,
                              const Track& track,
                              std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                              ZoneManager3D* zone_manager,
                              std::vector<std::pair<ControllerTransform*, LEDPosition3D*>>* ordered)
{
    if(!transforms || !ordered)
    {
        return;
    }
    ordered->clear();

    auto append_index = [&](int idx) {
        if(idx < 0 || idx >= (int)transforms->size())
        {
            return;
        }
        ControllerTransform* transform = (*transforms)[(size_t)idx].get();
        if(!transform || transform->hidden_by_virtual || !PackIncludesTransform(pack, transform))
        {
            return;
        }
        if(!TrackAppliesToTransform(pack, track, transform, idx, zone_manager))
        {
            return;
        }
        if(transform->world_positions_dirty)
        {
            ControllerLayout3D::UpdateWorldPositions(transform);
        }
        AppendMatchingLeds(transform, track.target, ordered);
    };

    if(track.target.kind == TargetKind::SceneZone && zone_manager)
    {
        Zone3D* zone = zone_manager->GetZoneByName(track.target.scene_zone_name);
        if(zone)
        {
            for(int idx : zone->GetControllers())
            {
                append_index(idx);
            }
            return;
        }
    }

    if(track.target.kind == TargetKind::All && !pack.devices.empty())
    {
        std::vector<bool> used(transforms->size(), false);
        for(const std::string& device : pack.devices)
        {
            for(int i = 0; i < (int)transforms->size(); ++i)
            {
                if(used[(size_t)i])
                {
                    continue;
                }
                ControllerTransform* transform = (*transforms)[(size_t)i].get();
                if(transform && TransformMatchesDevice(transform, device))
                {
                    used[(size_t)i] = true;
                    append_index(i);
                }
            }
        }
        for(int i = 0; i < (int)transforms->size(); ++i)
        {
            if(!used[(size_t)i])
            {
                append_index(i);
            }
        }
        return;
    }

    for(int i = 0; i < (int)transforms->size(); ++i)
    {
        append_index(i);
    }
}

void BuildSequenceAxesMap(const std::vector<std::pair<ControllerTransform*, LEDPosition3D*>>& ordered,
                          SeqAxesMap* out)
{
    if(!out)
    {
        return;
    }
    out->clear();
    const int n = (int)ordered.size();
    for(int i = 0; i < n; ++i)
    {
        ControllerTransform* t = ordered[(size_t)i].first;
        const float axis = (n <= 1) ? 0.0f : (float)i / (float)(n - 1);
        (*out)[t].push_back(axis);
    }
}


} // namespace applier_detail

void BuildSpatialAxesForTarget(const Pack& pack,
                               const Target& target,
                               const Clip& sample,
                               std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                               std::vector<float>* out_axes,
                               std::vector<int>* out_seeds,
                               std::vector<float>* out_nx,
                               std::vector<float>* out_ny,
                               std::vector<float>* out_nz,
                               ZoneManager3D* zone_manager,
                               const ApplySpatialContext* room_bounds)
{
    if(!out_axes || !out_seeds)
    {
        return;
    }
    out_axes->clear();
    out_seeds->clear();
    if(out_nx) { out_nx->clear(); }
    if(out_ny) { out_ny->clear(); }
    if(out_nz) { out_nz->clear(); }
    if(!transforms)
    {
        return;
    }

    Track probe;
    probe.target = target;
    const bool use_device = sample.axis_space == AxisSpace::Device;
    const bool use_sequence = ClipUsesSequenceAxis(sample);
    const bool use_room_box = ClipUsesRoomBoxBounds(sample);
    const bool angular = EffectAxisAngle(ClipFileId(sample)) && !use_sequence;

    std::vector<std::pair<ControllerTransform*, LEDPosition3D*>> ordered;
    applier_detail::BuildOrderedSequenceLeds(pack, probe, transforms, zone_manager, &ordered);

    applier_detail::SampleBounds shared_bounds;
    if(use_room_box)
    {
        if(!room_bounds || !room_bounds->has_world_bounds)
        {
            return;
        }
        shared_bounds.min_x = room_bounds->min_x;
        shared_bounds.max_x = room_bounds->max_x;
        shared_bounds.min_y = room_bounds->min_y;
        shared_bounds.max_y = room_bounds->max_y;
        shared_bounds.min_z = room_bounds->min_z;
        shared_bounds.max_z = room_bounds->max_z;
        shared_bounds.valid = true;
    }
    else if(!use_device)
    {
        for(const std::pair<ControllerTransform*, LEDPosition3D*>& pair : ordered)
        {
            if(pair.second)
            {
                applier_detail::ExpandBounds(&shared_bounds, pair.second->world_position);
            }
        }
    }

    if(use_sequence)
    {
        const int n = (int)ordered.size();
        for(int i = 0; i < n; ++i)
        {
            float axis = (n <= 1) ? 0.0f : (float)i / (float)(n - 1);
            if(DirectionInvertsAxis(sample.direction))
            {
                axis = 1.0f - axis;
            }
            out_axes->push_back(axis);
            LEDPosition3D* led = ordered[(size_t)i].second;
            out_seeds->push_back((int)(led->zone_idx * 4096u + led->led_idx));
            if(out_nx) { out_nx->push_back(axis); }
            if(out_ny) { out_ny->push_back(0.5f); }
            if(out_nz) { out_nz->push_back(0.5f); }
        }
        return;
    }

    for(int ti = 0; ti < (int)transforms->size(); ++ti)
    {
        ControllerTransform* transform = (*transforms)[(size_t)ti].get();
        if(!TrackAppliesToTransform(pack, probe, transform, ti, zone_manager))
        {
            continue;
        }
        if(transform->world_positions_dirty)
        {
            ControllerLayout3D::UpdateWorldPositions(transform);
        }

        std::vector<LEDPosition3D*> matching;
        matching.reserve(transform->led_positions.size());
        for(LEDPosition3D& led : transform->led_positions)
        {
            if(applier_detail::LedMatchesTarget(led, transform->controller, target))
            {
                matching.push_back(&led);
            }
        }
        if(matching.empty())
        {
            continue;
        }

        std::vector<Vector3D> sample_pos(matching.size());
        applier_detail::SampleBounds bounds;
        for(int i = 0; i < (int)matching.size(); ++i)
        {
            if(use_device)
            {
                sample_pos[(size_t)i] = Geometry3D::TransformWorldToLocalScaled(
                    matching[(size_t)i]->world_position, transform->transform);
                applier_detail::ExpandBounds(&bounds, sample_pos[(size_t)i]);
            }
            else
            {
                sample_pos[(size_t)i] = matching[(size_t)i]->world_position;
            }
        }
        if(!use_device)
        {
            bounds = shared_bounds;
        }
        if(!bounds.valid)
        {
            continue;
        }
        const float min_x = bounds.min_x, max_x = bounds.max_x;
        const float min_y = bounds.min_y, max_y = bounds.max_y;
        const float min_z = bounds.min_z, max_z = bounds.max_z;
        /* Same field mapping as ClipBatch so thumbnails match the LEDs. */
        const bool room_grid = ClipFieldUsesRoomGrid(sample, room_bounds);
        const Vector3D clip_origin = room_grid ? ResolveClipOriginGrid(sample, *room_bounds) : Vector3D{};
        for(int i = 0; i < (int)matching.size(); ++i)
        {
            const Vector3D& p = sample_pos[(size_t)i];
            if(room_grid)
            {
                float u = 0.5f, v = 0.5f, w = 0.5f;
                if(!RoomGridFieldUv(sample, *room_bounds, clip_origin, matching[(size_t)i]->room_position,
                                    &u, &v, &w))
                {
                    /* Outside the clip box: thumbnails have no unlit mask, so pin to the
                       nearest face (the LED itself stays dark in ClipBatch). */
                    const GridContext3D grid(room_bounds->grid_min_x, room_bounds->grid_max_x,
                                             room_bounds->grid_min_y, room_bounds->grid_max_y,
                                             room_bounds->grid_min_z, room_bounds->grid_max_z);
                    const EffectGridAxisHalfExtents e = MakeEffectGpuAtlasHalfExtents(
                        grid, clip_origin, std::clamp(sample.effect_size, 0.05f, 2.0f));
                    const Vector3D& rp = matching[(size_t)i]->room_position;
                    EffectGpuAtlasUvFromGrid(rp.x, rp.y, rp.z, clip_origin, e, &u, &v, &w);
                    u = std::clamp(u, 0.0f, 1.0f);
                    v = std::clamp(v, 0.0f, 1.0f);
                    w = std::clamp(w, 0.0f, 1.0f);
                }
                if(out_nx) { out_nx->push_back(u); }
                if(out_ny) { out_ny->push_back(v); }
                if(out_nz) { out_nz->push_back(w); }
            }
            if(angular)
            {
                out_axes->push_back(SampleSpinAngle(sample, p.x, p.y, p.z,
                                                    min_x, max_x, min_y, max_y, min_z, max_z));
            }
            else
            {
                out_axes->push_back(SampleAxisPos(sample, p.x, p.y, p.z,
                                                  min_x, max_x, min_y, max_y, min_z, max_z));
            }
            if(!room_grid)
            {
                const Vector3D in_box = applier_detail::PlaceInBox(p, bounds);
                if(out_nx) { out_nx->push_back(in_box.x); }
                if(out_ny) { out_ny->push_back(in_box.y); }
                if(out_nz) { out_nz->push_back(in_box.z); }
            }
            out_seeds->push_back((int)(matching[(size_t)i]->zone_idx * 4096u
                                       + matching[(size_t)i]->led_idx));
        }
    }
}

} // namespace Action
