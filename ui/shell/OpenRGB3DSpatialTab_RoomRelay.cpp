// SPDX-License-Identifier: GPL-2.0-or-later
/* Emitter + relay receivers, lit from what the emitters actually show.

   Runs after a frame has given every LED its final colour (end of the effect stack, and
   right before an Action / trigger / Movie Sync frame is flushed), so anything that drives
   the emitters drives the receivers too. Uses the shared light engine (RoomLight /
   RoomLightScene, the same lights and ray maps as the Real light overlay), so what the overlay
   shows is what the receivers get. The GPU adds it all up (RelayReceivers). */

#include "OpenRGB3DSpatialTab.h"
#include "ZoneGrid3D.h"

#include "ActionColorMath.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
#include "GridSpaceUtils.h"
#include "LEDPosition3D.h"
#include "RoomSpatialLightingUi.h"
#include "SpatialLighting/RelayReceivers.h"
#include "SpatialLighting/RoomLightScene.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "VirtualController3D.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
struct Relay
{
    RoomLightScene::ShownLights lights; /* of its emitters */
    RelayReceivers receivers;
    std::uint64_t last_pass = 0;
};
} // namespace

static std::unordered_map<const SpatialEffect3D*, Relay>& Relays()
{
    static std::unordered_map<const SpatialEffect3D*, Relay> relays;
    return relays;
}

namespace
{
struct ReceiverOut
{
    LEDPosition3D* led = nullptr;
    float r = 0.0f, g = 0.0f, b = 0.0f;
};
} // namespace

void OpenRGB3DSpatialTab::ApplyRoomRelayReceivers(std::unordered_set<RGBControllerInterface*>* touched)
{
    static std::uint64_t s_pass = 0;
    const std::uint64_t pass = ++s_pass;
    std::unordered_map<const SpatialEffect3D*, Relay>& models = Relays();

    /* Every enabled Emitter + relay layer in the stack, whether or not the stack is playing:
       the Action Editor and triggers can drive the emitters on their own. */
    std::vector<SpatialEffect3D*> relays;
    bool any_enabled = false;
    for(const std::unique_ptr<EffectInstance3D>& instance : effect_stack)
    {
        if(!instance || !instance->enabled || !instance->effect)
        {
            continue;
        }
        any_enabled = true;
        if(instance->effect->GetRoomOutputRole() == SpatialRoom::SpatialRoomOutputRole::EmitterRelay)
        {
            relays.push_back(instance->effect.get());
        }
    }
    /* Same rule as RenderEffectStack: the UI effect only plays when the stack has nothing enabled. */
    if(!any_enabled && effect_running && current_effect_ui
       && current_effect_ui->GetRoomOutputRole() == SpatialRoom::SpatialRoomOutputRole::EmitterRelay)
    {
        relays.push_back(current_effect_ui);
    }
    if(relays.empty() || controller_transforms.empty())
    {
        models.clear();
        return;
    }

    /* From an Action / trigger / Movie Sync frame: only relays whose emitters that frame
       painted. Checked before any setup, so frames that do not touch the emitters cost nothing.
       (Any enabled relay layer works with every source, stack playing or not; turn the layer
       off, or untick its receivers, to drive those devices directly.) */
    if(touched)
    {
        if(touched->empty())
        {
            return;
        }
        std::vector<SpatialEffect3D*> painted;
        for(SpatialEffect3D* relay : relays)
        {
            bool hit = false;
            for(int idx : relay->roomEmitterControllerIndices())
            {
                if(idx < 0 || idx >= (int)controller_transforms.size() || !controller_transforms[(size_t)idx])
                {
                    continue;
                }
                for(const LEDPosition3D& led : controller_transforms[(size_t)idx]->led_positions)
                {
                    if(led.controller && touched->count(led.controller))
                    {
                        hit = true;
                        break;
                    }
                }
                if(hit)
                {
                    break;
                }
            }
            if(hit)
            {
                painted.push_back(relay);
            }
            else if(models.count(relay))
            {
                models[relay].last_pass = pass + 1; /* survives this pass's prune */
            }
        }
        if(painted.empty())
        {
            return;
        }
        relays.swap(painted);
    }
    /* Every relay's emitters show the stack pattern, so none of them is ever a receiver. */
    std::unordered_set<int> all_emitters;
    for(SpatialEffect3D* relay : relays)
    {
        all_emitters.insert(relay->roomEmitterControllerIndices().begin(), relay->roomEmitterControllerIndices().end());
    }

    const GridContext3D room_grid = MakeRoomGridWithMappedLightsAnchor();
    const Vector3D room_center{room_grid.center_x, room_grid.center_y, room_grid.center_z};

    /* Physical controllers driven through a virtual one are painted via the virtual. */
    const std::unordered_set<RGBControllerInterface*> managed_by_virtual = ControllersUnderVirtuals(controller_transforms);
    const auto usable = [&](int idx) -> ControllerTransform* {
        if(idx < 0 || idx >= (int)controller_transforms.size())
        {
            return nullptr;
        }
        ControllerTransform* t = controller_transforms[(size_t)idx].get();
        if(!t || t->hidden_by_virtual)
        {
            return nullptr;
        }
        if(t->controller && managed_by_virtual.count(t->controller))
        {
            return nullptr;
        }
        if(t->world_positions_dirty)
        {
            ControllerLayout3D::UpdateWorldPositions(t);
        }
        return t;
    };

    /* The room's blockers, once for every relay (the same ones the overlay uses). */
    SpatialLightingSceneProvider::instance()->SetControllers(&controller_transforms);
    const RoomLightScene::Blockers& blockers = RoomLightScene::SharedBlockers(&controller_transforms, grid_scale_mm);

    std::unordered_map<LEDPosition3D*, size_t> out_slot;
    std::vector<ReceiverOut> outs;

    for(SpatialEffect3D* relay : relays)
    {
        const RoomSpatialLightingUi::RoomSpatialLightParams& lp = relay->roomRelayParams();

        /* Emitters -> the shared lights (and their ray maps), with this frame's colours. */
        std::unordered_set<int> emitter_set;
        for(int idx : relay->roomEmitterControllerIndices())
        {
            if(usable(idx))
            {
                emitter_set.insert(idx);
            }
        }
        Relay& entry = models[relay];
        entry.last_pass = pass;
        entry.lights.Update(controller_transforms, [&](int ti) { return emitter_set.count(ti) > 0; }, blockers, grid_scale_mm);

        /* Receivers. */
        std::vector<RelayReceivers::Receiver> receivers;
        std::vector<LEDPosition3D*> recv_led;
        for(int idx = 0; idx < (int)controller_transforms.size(); ++idx)
        {
            if(all_emitters.count(idx) || !relay->isRoomReceiverController(idx) || relay->isRoomEmitterController(idx))
            {
                continue;
            }
            ControllerTransform* t = usable(idx);
            if(!t)
            {
                continue;
            }
            const bool housed = RoomLightScene::HasHousing(t);
            for(LEDPosition3D& led : t->led_positions)
            {
                receivers.push_back({led.world_position, idx, (int)(&led - t->led_positions.data()), housed});
                recv_led.push_back(&led);
            }
        }
        if(recv_led.empty())
        {
            continue;
        }

        /* Light reach and Glow size are distances; Room fill and Room exposure set the exposure. */
        const float reach_mm = std::max(40.0f, lp.light_reach_mm);
        const float core_mm = std::clamp(lp.glow_radius_mm, 1.0f, reach_mm);
        RelayReceivers::Settings settings;
        settings.reach = std::max(1e-3f, MMToGridUnits(reach_mm, grid_scale_mm));
        settings.core2 = std::clamp((core_mm / reach_mm) * (core_mm / reach_mm), 1e-5f, 1.0f);
        /* Room fill 0% = no light, 35% (default) = the overlay's exposure; Room exposure (grid
           settings) scales both the overlay and every relay. */
        settings.exposure = 1.4f * std::clamp(lp.room_fill, 0.0f, 100.0f) / 35.0f
                            * (viewport ? viewport->GetRoomExposure() : 1.0f);
        settings.shadows = lp.use_occlusion;
        if(settings.shadows && lp.ao_strength > 0.01f)
        {
            const float room_diag = std::sqrt(room_grid.width * room_grid.width + room_grid.height * room_grid.height
                                              + room_grid.depth * room_grid.depth);
            settings.corner_shade = lp.ao_strength / 100.0f;
            settings.walls     = lp.use_room_walls;
            settings.room_low  = {room_grid.min_x, room_grid.min_y, room_grid.min_z};
            settings.room_high = {room_grid.max_x, room_grid.max_y, room_grid.max_z};
            settings.corner_span = std::clamp(std::max(settings.reach * 0.4f, room_diag * 0.05f), 0.5f, 18.0f);
            settings.room_center = room_center;
        }

        const QByteArray lit = entry.receivers.Draw(entry.lights, receivers, blockers, grid_scale_mm, settings);
        if(lit.isEmpty())
        {
            continue; /* the shader is not ready: they keep what they show */
        }
        for(size_t i = 0; i < recv_led.size(); ++i)
        {
            /* Receivers follow what the emitters show (their Brightness is already on them). */
            std::unordered_map<LEDPosition3D *, size_t>::iterator it = out_slot.find(recv_led[i]);
            if(it == out_slot.end())
            {
                it = out_slot.emplace(recv_led[i], outs.size()).first;
                outs.push_back({recv_led[i], 0.0f, 0.0f, 0.0f});
            }
            /* Two relays on one receiver: their light adds. */
            ReceiverOut& o = outs[it->second];
            const uchar* const from = reinterpret_cast<const uchar*>(lit.constData()) + i * 4u;
            o.r += Action::colormath::Srgb8ToLinear(from[0]);
            o.g += Action::colormath::Srgb8ToLinear(from[1]);
            o.b += Action::colormath::Srgb8ToLinear(from[2]);
        }
    }

    for(std::unordered_map<const SpatialEffect3D *, Relay>::iterator it = models.begin(); it != models.end();)
    {
        it = (it->second.last_pass >= pass) ? std::next(it) : models.erase(it);
    }

    for(const ReceiverOut& o : outs)
    {
        const RGBColor c = ToRGBColor(Action::colormath::LinearToSrgb8(o.r),
                                      Action::colormath::LinearToSrgb8(o.g),
                                      Action::colormath::LinearToSrgb8(o.b));
        LEDPosition3D& led = *o.led;
        led.preview_color = c;
        unsigned int global = 0;
        if(led.controller && DeviceLedSender::GlobalLedIndex(led.controller, led.zone_idx, led.led_idx, &global))
        {
            /* Effect loop and Action / trigger / Movie Sync frames alike stage it for the device's
               sender; an Action frame's own flush (touched) sends it with the rest. */
            DeviceLedSender::Set(led.controller, global, c);
            if(touched)
            {
                touched->insert(led.controller);
            }
        }
    }
}
