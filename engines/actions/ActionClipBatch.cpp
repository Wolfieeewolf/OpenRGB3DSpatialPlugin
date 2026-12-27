// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionApplierDetail.h"
#include "ActionColorMath.h"
#include "ActionField.h"
#include "ControllerLayout3D.h"
#include "EffectInstance3D.h"
#include "Geometry3DUtils.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialEffect3D.h"

#include <algorithm>

namespace Action
{
namespace applier_detail
{

/* Points along one edge of the room grid's picture. */
static constexpr int kOverlayEdge = 20;

ClipBatch::ClipBatch(const Clip& clip, int local_ms) : clip_(clip), local_ms_(local_ms)
{
    const std::string id = script::FileId(clip);
    if(field::Uses(id))
    {
        source_ = Source::Field;
    }
    else if(IsMediaClip(clip))
    {
        source_ = Source::Picture;
    }
    else
    {
        source_ = script::GpuCapable(id) ? Source::Script : Source::Interpreter;
    }
}

void ClipBatch::AddFieldPoint(const Vector3D& in_box, bool outside)
{
    float u = in_box.x;
    float v = in_box.y;
    ApplyClipUvTransform(clip_, &u, &v);
    field_.xyz.insert(field_.xyz.end(), {u, v, in_box.z});
    outside_.push_back(outside ? 1 : 0);
}

void ClipBatch::AddDevice(ControllerTransform* transform,
                          const Target& target,
                          const SampleBounds* shared_box,
                          const std::vector<float>* sequence_axes)
{
    if(!transform)
    {
        return;
    }
    ControllerLayout3D::EnsureWorldPositions(transform);
    const std::vector<LEDPosition3D*> matching = MatchingLeds(transform, target);
    const std::size_t first = leds_.size();
    const std::size_t n = matching.size();
    leds_.insert(leds_.end(), matching.begin(), matching.end());
    if(n == 0)
    {
        return;
    }
    controllers_.insert(controllers_.end(), n, transform->controller);

    const bool own_space = clip_.axis_space == AxisSpace::Device;
    const bool sequence  = ClipUsesSequenceAxis(clip_) && sequence_axes && sequence_axes->size() == n;
    std::vector<Vector3D> at(n);
    SampleBounds box;
    for(std::size_t i = 0; i < n; ++i)
    {
        const Vector3D& world = leds_[first + i]->world_position;
        at[i] = own_space ? Geometry3D::TransformWorldToLocalScaled(world, transform->transform) : world;
        ExpandBounds(&box, at[i]);
    }
    if(!own_space && shared_box && shared_box->valid)
    {
        box = *shared_box;
    }

    /* How far along the clip's axis an LED is, 0..1. */
    const bool spin = script::AxisAngle(script::FileId(clip_));
    const auto axis_of = [&](std::size_t i) -> float {
        if(sequence)
        {
            const float axis = (*sequence_axes)[i];
            return DirectionInvertsAxis(clip_.direction) ? 1.0f - axis : axis;
        }
        const Vector3D& p = at[i];
        return spin ? SampleSpinAngle(clip_, p.x, p.y, p.z, box.min_x, box.max_x, box.min_y, box.max_y, box.min_z, box.max_z)
                    : SampleAxisPos(clip_, p.x, p.y, p.z, box.min_x, box.max_x, box.min_y, box.max_y, box.min_z, box.max_z);
    };

    switch(source_)
    {
        case Source::Field:
        {
            /* A clip over the whole room maps like a stack effect: around its own centre, dark outside
               its box. On a device or a track's lights the box is theirs. */
            const ApplySpatialContext* const room = box.room_ctx;
            const bool room_grid = ClipFieldUsesRoomGrid(clip_, room);
            const Vector3D origin = room_grid ? ResolveClipOriginGrid(clip_, *room) : Vector3D{};
            field_.box = room_grid ? ClipBoxOf(clip_, *room)
                                   : field::Box{{box.max_x - box.min_x, box.max_y - box.min_y, box.max_z - box.min_z}};
            field_.lights += n;
            for(std::size_t i = 0; i < n; ++i)
            {
                if(room_grid)
                {
                    Vector3D p{0.5f, 0.5f, 0.5f};
                    const bool inside = RoomGridFieldUv(clip_, *room, origin, leds_[first + i]->world_position, &p.x, &p.y, &p.z);
                    AddFieldPoint(p, !inside);
                }
                else
                {
                    AddFieldPoint(PlaceInBox(at[i], box), false);
                }
            }
            break;
        }
        case Source::Picture:
        {
            const MediaPlane plane(box.min_x, box.max_x, box.min_y, box.max_y, box.min_z, box.max_z);
            for(std::size_t i = 0; i < n; ++i)
            {
                media_.push_back(sequence ? MediaPointOnStrip(axis_of(i)) : plane.At(at[i].x, at[i].y, at[i].z));
            }
            break;
        }
        case Source::Script:
        case Source::Interpreter:
        {
            const bool world = !sequence && script::UsesWorld(script::FileId(clip_));
            for(std::size_t i = 0; i < n; ++i)
            {
                const LEDPosition3D& led = *leds_[first + i];
                const int seed = (int)(led.zone_idx * 4096u + led.led_idx);
                const Vector3D& p = at[i];
                if(source_ == Source::Script)
                {
                    script::GpuLedInput in;
                    if(world)
                    {
                        BuildScriptInputAtWorld(clip_, p.x, p.y, p.z, box.min_x, box.max_x, box.min_y, box.max_y,
                                                box.min_z, box.max_z, seed, &in);
                    }
                    else
                    {
                        BuildScriptInputAtAxis(clip_, axis_of(i), seed, &in);
                    }
                    script_.push_back(in);
                    continue;
                }
                RGBColor color = 0;
                float intensity = 0.0f;
                const bool on = world
                    ? EvaluateClipAtWorld(clip_, local_ms_, p.x, p.y, p.z, box.min_x, box.max_x, box.min_y, box.max_y,
                                          box.min_z, box.max_z, seed, &color, &intensity)
                    : EvaluateClipAtAxis(clip_, local_ms_, axis_of(i), seed, &color, &intensity);
                const char texel[4] = {(char)RGBGetRValue(color), (char)RGBGetGValue(color), (char)RGBGetBValue(color),
                                       (char)(on ? 255 : 0)};
                colours_.append(texel, 4);
            }
            break;
        }
    }
}

void ClipBatch::AddRoom(const ApplySpatialContext& room)
{
    if(!room.has_room_grid || clip_.axis_space == AxisSpace::Device || ClipUsesSequenceAxis(clip_)
       || !ClipUsesRoomBoxBounds(clip_))
    {
        return;
    }
    const bool field = source_ == Source::Field && ClipFieldUsesRoomGrid(clip_, &room);
    if(!field && !(source_ == Source::Script && room.has_world_bounds))
    {
        return;
    }
    const Vector3D origin = ResolveClipOriginGrid(clip_, room);
    const bool world = script::UsesWorld(script::FileId(clip_));
    const bool spin  = script::AxisAngle(script::FileId(clip_));
    const auto along = [](float low, float high, int i) -> float {
        return low + (high - low) * (float)i / (float)(kOverlayEdge - 1);
    };
    for(int i = 0; i < kOverlayEdge * kOverlayEdge * kOverlayEdge; ++i)
    {
        const Vector3D p{along(room.grid_min_x, room.grid_max_x, i % kOverlayEdge),
                         along(room.grid_min_y, room.grid_max_y, i / kOverlayEdge % kOverlayEdge),
                         along(room.grid_min_z, room.grid_max_z, i / (kOverlayEdge * kOverlayEdge))};
        if(field)
        {
            Vector3D in_box{0.5f, 0.5f, 0.5f};
            const bool inside = RoomGridFieldUv(clip_, room, origin, p, &in_box.x, &in_box.y, &in_box.z);
            AddFieldPoint(in_box, !inside);
            continue;
        }
        script::GpuLedInput in;
        if(world)
        {
            BuildScriptInputAtWorld(clip_, p.x, p.y, p.z, room.min_x, room.max_x, room.min_y, room.max_y,
                                    room.min_z, room.max_z, i, &in);
        }
        else
        {
            const float axis = spin
                ? SampleSpinAngle(clip_, p.x, p.y, p.z, room.min_x, room.max_x, room.min_y, room.max_y, room.min_z, room.max_z)
                : SampleAxisPos(clip_, p.x, p.y, p.z, room.min_x, room.max_x, room.min_y, room.max_y, room.min_z, room.max_z);
            BuildScriptInputAtAxis(clip_, axis, i, &in);
        }
        script_.push_back(in);
    }
}

void ClipBatch::Ask(EffectGpu::Output& output)
{
    bool asked = false;
    switch(source_)
    {
        case Source::Field:
        {
            std::vector<unsigned char> beyond;
            asked = field::Ask(clip_, local_ms_, field_, output, &beyond);
            for(std::size_t i = 0; i < beyond.size(); ++i)
            {
                outside_[i] |= beyond[i];
            }
            break;
        }
        case Source::Picture:
            asked = AskMedia(clip_, local_ms_, media_, output);
            break;
        case Source::Script:
            asked = script::AskBatch(script::FileId(clip_), clip_, local_ms_, script_, output);
            break;
        case Source::Interpreter:
            break;
    }
    output_ = asked ? &output : nullptr;
}

bool ClipBatch::ColourAt(std::size_t i, float intensity, float (&rgb)[3]) const
{
    const unsigned char* const from = reinterpret_cast<const unsigned char*>(colours_.constData()) + i * 4u;
    /* Off means that the clip does not add anything here: what others painted stays. */
    switch(source_)
    {
        case Source::Field:
            if(outside_[i] || std::max(from[0], std::max(from[1], from[2])) < 6) /* 2 % */
            {
                return false;
            }
            break;
        case Source::Picture:
            if(from[3] == 0)
            {
                return false;
            }
            break;
        default:
            if(from[3] < 128)
            {
                return false;
            }
            break;
    }
    for(int c = 0; c < 3; ++c)
    {
        rgb[c] = std::clamp(from[c] / 255.0f * intensity, 0.0f, 1.0f);
    }
    return true;
}

void ClipBatch::Paint(std::unordered_set<RGBControllerInterface*>* touched, std::vector<float>* overlay)
{
    if(output_)
    {
        colours_ = output_->Take();
    }
    const std::size_t points = std::max(std::max(field_.xyz.size() / 3u, media_.size()), std::max(script_.size(), leds_.size()));
    if(points == 0 || (std::size_t)colours_.size() != points * 4u)
    {
        return;
    }
    float intensity = 1.0f; /* scripts see to it by themselves */
    if(source_ == Source::Field || source_ == Source::Picture)
    {
        if(source_ == Source::Field)
        {
            field::Colour(clip_, &colours_);
        }
        intensity = std::clamp(clip_.intensity, 0.0f, 1.0f);
        ModulateClipIntensity(clip_, ClipSpanProgress(clip_, local_ms_), ClipPeriodProgress(clip_, local_ms_), &intensity);
    }

    float rgb[3];
    for(std::size_t i = 0; i < leds_.size(); ++i)
    {
        if(ColourAt(i, intensity, rgb))
        {
            PaintClipLed(*leds_[i], controllers_[i], clip_, rgb[0], rgb[1], rgb[2], TrailClockMs(), touched);
        }
    }
    if(!overlay || points == leds_.size())
    {
        return;
    }
    namespace cm = colormath;
    const int mode = (int)clip_.blend;
    for(std::size_t i = leds_.size(); i < points; ++i)
    {
        if(ColourAt(i, intensity, rgb))
        {
            overlay->resize((points - leds_.size()) * 3u, 0.0f);
            float* const mix = &(*overlay)[(i - leds_.size()) * 3u];
            for(int c = 0; c < 3; ++c)
            {
                mix[c] = cm::Blend(mode, mix[c], cm::SrgbToLinear(rgb[c]));
            }
        }
    }
}

void AppendRoomOverlay(const std::vector<float>& mix, const ApplySpatialContext& room, std::vector<GpuRoomGridOverlayLayer>* out)
{
    constexpr std::size_t kPoints = (std::size_t)kOverlayEdge * kOverlayEdge * kOverlayEdge;
    if(mix.size() != kPoints * 3u)
    {
        return;
    }
    GpuRoomGridOverlayLayer layer;
    layer.kind = GpuRoomGridOverlayLayer::KindVolumeAtlas;
    layer.atlas_n = kOverlayEdge;
    layer.atlas_rgba.resize(kPoints * 4u);
    for(std::size_t i = 0; i < kPoints; ++i)
    {
        for(int c = 0; c < 3; ++c)
        {
            layer.atlas_rgba[i * 4u + c] = (unsigned char)colormath::LinearToSrgb8(mix[i * 3u + c]);
        }
        layer.atlas_rgba[i * 4u + 3u] = 255;
    }
    layer.finish_mode = GpuRoomGridOverlayLayer::FinishRgb;
    layer.blend_mode = (int)BlendMode::REPLACE; /* already the finished mix of every clip */
    layer.place = GpuRoomGridOverlayLayer::PlaceRoom;
    const float low[3]  = {room.grid_min_x, room.grid_min_y, room.grid_min_z};
    const float high[3] = {room.grid_max_x, room.grid_max_y, room.grid_max_z};
    for(int c = 0; c < 3; ++c)
    {
        layer.room_min[c] = low[c];
        layer.room_max[c] = high[c];
        layer.origin[c]   = 0.5f * (low[c] + high[c]);
        layer.half_ext[c] = 0.5f * (high[c] - low[c]);
    }
    out->push_back(std::move(layer));
}

} // namespace applier_detail
} // namespace Action
