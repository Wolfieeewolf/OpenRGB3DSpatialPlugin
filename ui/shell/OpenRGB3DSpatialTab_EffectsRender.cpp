// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "EffectListManager3D.h"
#include "ZoneGrid3D.h"
#include "ScreenMirror.h"
#include "ScreenCaptureManager.h"
#include "ReactiveInputManager.h"
#include "ReactiveInputTypes.h"
#include "PluginLog.h"
#include "ControllerLayout3D.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "VirtualController3D.h"
#include "LEDPosition3D.h"
#include "ZoneManager3D.h"
#include "DeviceLedSender.h"
#include "gpu/EffectGpu.h"
#include "PluginUiUtils.h"
#include "Game/RoomSampleConfigPublisher.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include "GpuRoomGridOverlay.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>
#include <memory>
#include <QTimer>

/*---------------------------------------------------------*\
| Changes whenever any LED position is recomputed or a      |
| device is added, removed, hidden or swapped. Data built   |
| from the LED layout is rebuilt only when this moves.      |
| Call after EnsureWorldPositions on every transform.       |
\*---------------------------------------------------------*/
static std::uint64_t SceneLayoutKey(const std::vector<std::unique_ptr<ControllerTransform>>& transforms)
{
    std::uint64_t k = 1469598103934665603ull ^ (std::uint64_t)ControllerLayout3D::LayoutRevision();
    auto mix = [&k](std::uint64_t v) { k = (k ^ v) * 1099511628211ull; };
    for(const std::unique_ptr<ControllerTransform>& t : transforms)
    {
        mix(reinterpret_cast<std::uintptr_t>(t.get()));
        if(t)
        {
            mix(reinterpret_cast<std::uintptr_t>(t->controller));
            mix(t->hidden_by_virtual ? 1u : 0u);
            mix((std::uint64_t)t->led_positions.size());
        }
    }
    return k;
}

/* Window thread only: the layout key each per-frame consumer last built from. */
static std::uint64_t g_room_config_layout_key = 0;
static std::uint64_t g_reactive_layout_key = 0;

namespace
{
struct RenderEffectSlot
{
    SpatialEffect3D* effect = nullptr;
    int zone_index = -1;
    BlendMode blend_mode = BlendMode::REPLACE;
};

/** One layer as one device shows it. */
struct StackLayerOnDevice
{
    SpatialEffect3D* effect = nullptr;
    size_t effect_idx = 0;
    BlendMode blend_mode = BlendMode::REPLACE;
    const GridContext3D* grid = nullptr;
    bool on_canvas = false;
    size_t first_light = 0; /* of the device, in the effect's LightSet */
};
} // namespace

/** Room-grid GPU overlay (dense atlas preview) — uses same prepared grids as LED eval.
    While effects run (`still` false) a picture is only made once the view has drawn the last
    one, so a slow or hidden 3D view costs the LEDs nothing. */
static void RefreshGpuRoomGridOverlay(LEDViewport3D* viewport,
                                      const GridContext3D& room,
                                      float effect_time,
                                      const std::vector<RenderEffectSlot>& overlay_slots,
                                      const std::vector<const GridContext3D*>& prepared_grids,
                                      bool still)
{
    if(!viewport->GetShowRoomGridOverlay())
    {
        viewport->ClearGpuRoomGridOverlayLayers();
        return;
    }
    /* Viewport freeze: keep the last baked overlay — do NOT clear.
       Do not gate on isVisible(): a momentarily non-visible view still needs
       idle/stop re-bakes so layers are ready when paints resume. */
    if(!viewport->IsViewportPaintingEnabled())
    {
        return;
    }
    if(overlay_slots.empty())
    {
        viewport->ClearRoomGridOverlayBounds();
        viewport->ClearGpuRoomGridOverlayLayers();
        return;
    }

    viewport->SetRoomGridOverlayBounds(room.min_x, room.max_x, room.min_y, room.max_y, room.min_z, room.max_z);
    /* Real light reads the LEDs' own colours in the viewport: no effect layers to bake. */
    if(viewport->GetRoomGridOverlayMode() == LEDViewport3D::OverlayRealLight)
    {
        viewport->ClearGpuRoomGridOverlayLayers();
        return;
    }

    if(!still && !viewport->WantsOverlayLayers())
    {
        return;
    }

    std::vector<GpuRoomGridOverlayLayer> gpu_layers;
    gpu_layers.reserve(std::min(overlay_slots.size(), (size_t)GpuRoomGridOverlayLayer::kMaxLayers));
    for(size_t effect_idx = 0; effect_idx < overlay_slots.size(); ++effect_idx)
    {
        const RenderEffectSlot& slot = overlay_slots[effect_idx];
        if(effect_idx >= prepared_grids.size() || !prepared_grids[effect_idx])
        {
            continue;
        }
        if(gpu_layers.size() >= (size_t)GpuRoomGridOverlayLayer::kMaxLayers)
        {
            break;
        }
        GpuRoomGridOverlayLayer layer;
        /* Soft-fail per layer — one miss must not wipe a good previous overlay. */
        if(!slot.effect->TryFillGpuRoomGridOverlayLayer(layer,
                                                        *prepared_grids[effect_idx],
                                                        slot.effect->FrameTime(effect_time)))
        {
            continue;
        }
        slot.effect->FillOverlayOutput(layer, *prepared_grids[effect_idx]);
        slot.effect->AddPatternPicture(layer, prepared_grids[effect_idx]->IsPreview());
        layer.blend_mode = (int)slot.blend_mode;
        gpu_layers.push_back(std::move(layer));
    }

    if(!gpu_layers.empty())
    {
        viewport->SetGpuRoomGridOverlayLayers(std::move(gpu_layers));
    }
    /* Empty bake: keep previous owned layers (Stop/idle GPU miss). Never Clear here —
       clearing would drop back to the empty-stack guide lattice mid-playback. */
}

static std::string PreferReactiveLedName(RGBControllerInterface* ctrl, const LEDPosition3D& led)
{
    if(!ctrl)
    {
        return {};
    }
    auto score = [](const std::string& n) -> int {
        if(n.empty())
        {
            return 0;
        }
        if(n.size() >= 4 && (n.compare(0, 4, "Key:") == 0 || n.compare(0, 4, "key:") == 0))
        {
            return 3;
        }
        return 1;
    };
    auto better = [&score](const std::string& a, const std::string& b) -> std::string {
        return (score(b) > score(a)) ? b : a;
    };
    auto named = [ctrl, &better](unsigned int idx) -> std::string {
        if(idx >= ctrl->GetLEDCount())
        {
            return {};
        }
        return better(ctrl->GetLEDName(idx), ctrl->GetLEDDisplayName(idx));
    };
    std::string as_global;
    std::string as_zone;
    as_global = named(led.led_idx);
    if(led.zone_idx < ctrl->GetZoneCount())
    {
        as_zone = named(ctrl->GetZoneStartIndex(led.zone_idx) + led.led_idx);
    }
    return (score(as_zone) >= score(as_global)) ? as_zone : as_global;
}

/** The grid each layer works in: the room, or one of its own (kept in `own`). Null: it is aimed at
    something without lights. Every layer is then set up for this frame. */
static std::vector<const GridContext3D*> PrepareLayers(const std::vector<RenderEffectSlot>& layers,
                                                       ZoneManager3D* zone_manager,
                                                       const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                                       const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                                       const GridContext3D& room,
                                                       float effect_time,
                                                       std::vector<std::unique_ptr<GridContext3D>>& own)
{
    std::vector<const GridContext3D*> grids(layers.size(), nullptr);
    for(size_t i = 0; i < layers.size(); ++i)
    {
        SpatialEffect3D* effect = layers[i].effect;
        std::unique_ptr<GridContext3D> grid = MakeLayerGrid(*effect, zone_manager, controller_transforms,
                                                            layers[i].zone_index, under_virtuals, room);
        if(!grid && effect->UseZoneGrid() && layers[i].zone_index != -1)
        {
            continue;
        }
        grids[i] = grid ? grid.get() : &room;
        own.push_back(std::move(grid));
        effect->StartFrame(effect_time, *grids[i]);
        effect->PrepareGpuFields(effect->FrameTime(effect_time), *grids[i]);
        effect->PreparePattern(effect->FrameTime(effect_time), *grids[i]);
    }
    return grids;
}

static bool ShouldApplyStackLayerToController(const SpatialEffect3D* effect,
                                       size_t effect_index,
                                       size_t relay_stack_index,
                                       bool has_relay_stack,
                                       int ctrl_idx)
{
    /* Below the relay, and what is not part of one, shows on the relays' emitters only. */
    if(has_relay_stack && !SpatialLightingSceneProvider::instance()->isEmitterController(ctrl_idx)
       && (effect->GetRoomOutputRole() == SpatialRoom::SpatialRoomOutputRole::Direct || effect_index < relay_stack_index))
    {
        return false;
    }
    if(!effect->appliesRoomOutputToController(ctrl_idx))
    {
        return false;
    }
    /* A relay layer paints only its own emitters: its receivers are lit by the relay pass,
       and on another relay's emitters it would only paint black over their pattern. */
    if(effect->GetRoomOutputRole() == SpatialRoom::SpatialRoomOutputRole::EmitterRelay
       && !effect->isRoomEmitterController(ctrl_idx))
    {
        return false;
    }
    return true;
}

void OpenRGB3DSpatialTab::RefreshRoomGridOverlayPreview()
{
    if(!viewport->GetShowRoomGridOverlay())
    {
        viewport->ClearRoomGridOverlayBounds();
        viewport->ClearGpuRoomGridOverlayLayers();
        return;
    }
    /* Tab/viewport freeze: leave frozen layers in place for the next paint. */
    if(!viewport->IsViewportPaintingEnabled())
    {
        return;
    }

    GridContext3D room_grid = MakeRoomGridWithMappedLightsAnchor();
    /* Always publish room bounds so the sample-lattice guide draws with an empty stack. */
    viewport->SetRoomGridOverlayBounds(room_grid.min_x, room_grid.max_x, room_grid.min_y, room_grid.max_y,
                                       room_grid.min_z, room_grid.max_z);

    std::vector<RenderEffectSlot> overlay_slots;
    overlay_slots.reserve(effect_stack.size());
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        if(layer->enabled)
        {
            ApplyStackOriginComboToEffect(layer->effect.get());
            overlay_slots.push_back({layer->effect.get(), layer->zone_index, layer->blend_mode});
        }
    }
    if(overlay_slots.empty())
    {
        /* No effect to shade — keep bounds, drop atlas layers so Draw shows the guide lattice. */
        viewport->ClearGpuRoomGridOverlayLayers();
        viewport->update();
        return;
    }

    const std::unordered_set<RGBControllerInterface*> managed = ControllersUnderVirtuals(controller_transforms);

    /* Own range, so a preview pass never shares a sequence number with an LED frame (the
       per-frame caches keyed on it would treat one as the other). */
    static uint64_t s_overlay_preview_seq = GridContext3D::kPreviewSequence;
    room_grid.render_sequence = ++s_overlay_preview_seq;
    std::vector<std::unique_ptr<GridContext3D>> own_grids;
    const std::vector<const GridContext3D*> grids = PrepareLayers(overlay_slots, zone_manager.get(), controller_transforms,
                                                                  managed, room_grid, effect_time, own_grids);

    RefreshGpuRoomGridOverlay(viewport, room_grid, effect_time, overlay_slots, grids, true);
    viewport->update();

    /* A layer was left out for now (see TakeSkipped): draw again soon. */
    if(EffectGpu::TakeSkipped() && !overlay_preview_again_)
    {
        overlay_preview_again_ = true;
        QTimer::singleShot(150, this, [this]() {
            overlay_preview_again_ = false;
            if(!effect_running)
            {
                RefreshRoomGridOverlayPreview();
            }
        });
    }
}

void OpenRGB3DSpatialTab::RenderEffectStack()
{
    /* What all layers need from the GPU goes there together and is read back once. */
    EffectGpu::FrameScope gpu_frame;
    SyncReactiveInputSession();

    if(controller_transforms.empty())
    {
        return;
    }

    SpatialLightingSceneProvider::instance()->SetControllers(&controller_transforms);

    static uint64_t s_effect_render_sequence = 0;
    GridContext3D room_grid = MakeRoomGridWithMappedLightsAnchor(); /* a baked hub, not a live chase */
    room_grid.render_sequence = ++s_effect_render_sequence;

    // LED-first Room Ambilight: publish against the whole room and every light in it.
    // (A layer's own grid must not be used for room bounds - that mapped LEDs to the wrong side.)
    {
        RoomSampleConfigPublisher::SetPublishRoomGrid(room_grid);
        for(const std::unique_ptr<ControllerTransform>& transform : controller_transforms)
        {
            if(transform)
            {
                ControllerLayout3D::EnsureWorldPositions(transform.get());
            }
        }
        /* LED positions change only on layout edits: hand them over again only then. */
        const std::uint64_t layout_key = SceneLayoutKey(controller_transforms);
        if(layout_key != g_room_config_layout_key)
        {
            g_room_config_layout_key = layout_key;
            std::vector<float> led_xyz;
            led_xyz.reserve(4096);
            for(const std::unique_ptr<ControllerTransform>& transform : controller_transforms)
            {
                if(!transform || transform->hidden_by_virtual)
                {
                    continue;
                }
                for(const LEDPosition3D& led : transform->led_positions)
                {
                    led_xyz.push_back(led.world_position.x);
                    led_xyz.push_back(led.world_position.y);
                    led_xyz.push_back(led.world_position.z);
                }
            }
            RoomSampleConfigPublisher::SetFrameLedRoomPositions(
                led_xyz.empty() ? nullptr : led_xyz.data(),
                led_xyz.size() / 3u);
        }
    }

    std::vector<RenderEffectSlot> active_effects;
    active_effects.reserve(effect_stack.size());

    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        if(layer->enabled)
        {
            active_effects.push_back({layer->effect.get(), layer->zone_index, layer->blend_mode});
        }
    }

    struct RenderTickSnapshotGuard
    {
        ScreenCaptureManager& mgr;
        explicit RenderTickSnapshotGuard(ScreenCaptureManager& m)
            : mgr(m)
        {
            mgr.BeginRenderTickSnapshot();
        }
        ~RenderTickSnapshotGuard()
        {
            mgr.EndRenderTickSnapshot();
        }
        RenderTickSnapshotGuard(const RenderTickSnapshotGuard&) = delete;
        RenderTickSnapshotGuard& operator=(const RenderTickSnapshotGuard&) = delete;
    };
    RenderTickSnapshotGuard render_tick_snapshot_guard(ScreenCaptureManager::Instance());

    for(size_t idx = 0; idx < active_effects.size(); idx++)
    {
        SpatialEffect3D* effect = active_effects[idx].effect;
        /* Unlocked volume boxes own their world origin — do not let the stack
           Spatial Anchor yank GetEffectOriginGrid off the gizmo every frame. */
        if(effect->GetVolumeToolsUnlocked() && effect->HasVolumeWorldOrigin())
        {
            continue;
        }
        if(effect->GetEffectInfo().keeps_own_origin)
        {
            continue;
        }
        const StackOrigin stack_origin = ChosenStackOrigin(*effect);
        effect->SetReferenceMode(stack_origin.mode);
        if(stack_origin.mode == REF_MODE_CUSTOM_POINT)
        {
            effect->SetCustomReferencePoint(stack_origin.point);
        }
    }

    const std::unordered_set<RGBControllerInterface*> under_virtuals = ControllersUnderVirtuals(controller_transforms);
    /* Emitter + relay: every relay layer's emitters show the stack's pattern on one emitter
       canvas; the first relay layer sets where the stack starts reaching non-emitters.
       Receivers are lit after every LED has its final colour, by ApplyRoomRelayReceivers
       (room light model, cached visibility). */
    size_t relay_stack_index = active_effects.size();
    SpatialEffect3D* relay_layer_effect = nullptr;
    std::unordered_set<int> relay_emitter_controllers;
    std::unordered_set<int> relay_receiver_controllers;
    std::unique_ptr<GridContext3D> emitter_canvas;
    {
        std::vector<SpatialEffect3D*> relays;
        for(size_t i = 0; i < active_effects.size(); ++i)
        {
            SpatialEffect3D* effect = active_effects[i].effect;
            if(effect->GetRoomOutputRole() == SpatialRoom::SpatialRoomOutputRole::EmitterRelay)
            {
                if(!relay_layer_effect)
                {
                    relay_stack_index = i;
                    relay_layer_effect = effect;
                }
                relays.push_back(effect);
            }
        }

        for(SpatialEffect3D* relay : relays)
        {
            for(int idx : relay->roomEmitterControllerIndices())
            {
                relay_emitter_controllers.insert(idx);
            }
        }
        for(SpatialEffect3D* relay : relays)
        {
            for(int idx = 0; idx < (int)controller_transforms.size(); ++idx)
            {
                if(!relay_emitter_controllers.count(idx) && relay->isRoomReceiverController(idx)
                   && !relay->isRoomEmitterController(idx))
                {
                    relay_receiver_controllers.insert(idx);
                }
            }
        }
        if(relay_layer_effect && !relay_emitter_controllers.empty())
        {
            emitter_canvas = MakeEmitterGrid(controller_transforms, relay_emitter_controllers, under_virtuals,
                                             room_grid.grid_scale_mm);
            if(emitter_canvas)
            {
                emitter_canvas->render_sequence = room_grid.render_sequence;
            }
        }
        SpatialLightingSceneProvider::instance()->SetRelayEmitterControllers(relay_emitter_controllers);
    }

    if(ReactiveInputManager* reactive_mgr = ReactiveInputManager::instance())
    {
        if(!reactive_mgr->isRunning())
        {
            g_reactive_layout_key = 0; /* stopping clears its layout: rebuild on the next start */
        }
        /* Names, device types and USB ids are read from each device (taking its lock), so
           the layout is rebuilt only when it changed, not every frame. */
        else if(SceneLayoutKey(controller_transforms) != g_reactive_layout_key)
        {
            g_reactive_layout_key = SceneLayoutKey(controller_transforms);
            std::vector<ReactiveLedSample> samples;
            samples.reserve(256);
            for(const std::unique_ptr<ControllerTransform>& transform : controller_transforms)
            {
                if(!transform || transform->hidden_by_virtual)
                {
                    continue;
                }
                for(const LEDPosition3D& led : transform->led_positions)
                {
                    RGBControllerInterface* ctrl = led.controller;
                    if(!ctrl)
                    {
                        continue;
                    }
                    ReactiveLedSample sample{};
                    sample.type = ctrl->GetDeviceType();
                    sample.name = PreferReactiveLedName(ctrl, led);
                    sample.room_position = led.world_position;
                    sample.local_position = led.local_position;
                    sample.device_id = reinterpret_cast<std::uintptr_t>(ctrl);
                    ParseHidVidPid(ctrl->GetLocation(), &sample.vid, &sample.pid);
                    samples.push_back(std::move(sample));
                }
            }
            reactive_mgr->SetLayoutSnapshot(std::move(samples));
        }
    }

    std::vector<std::unique_ptr<GridContext3D>> own_grids;
    const std::vector<const GridContext3D*> prepared_grids = PrepareLayers(active_effects, zone_manager.get(),
                                                                           controller_transforms, under_virtuals, room_grid,
                                                                           effect_time, own_grids);

    if(active_effects.empty())
    {
        RefreshRoomGridOverlayPreview(); /* the bare grid */
    }
    else
    {
        RefreshGpuRoomGridOverlay(viewport, room_grid, effect_time, active_effects, prepared_grids, false);
    }

    /* The devices that show the stack. Without a layer they go dark. */
    std::vector<size_t> shown;
    for(size_t ctrl_idx = 0; ctrl_idx < controller_transforms.size(); ++ctrl_idx)
    {
        ControllerTransform* transform = controller_transforms[ctrl_idx].get();
        if(transform && !transform->hidden_by_virtual && !under_virtuals.count(transform->controller)
           && !relay_receiver_controllers.count((int)ctrl_idx)) /* lit by ApplyRoomRelayReceivers, later */
        {
            ControllerLayout3D::EnsureWorldPositions(transform);
            shown.push_back(ctrl_idx);
        }
    }

    /* Which layers each device shows, worked out once per device instead of for every LED. */
    std::vector<std::vector<StackLayerOnDevice>> device_layers(controller_transforms.size());
    std::vector<SpatialEffect3D::LightSet> room_lights(active_effects.size());
    /* A relay's emitters sample on their own canvas, not on the slot's grid. */
    std::vector<SpatialEffect3D::LightSet> canvas_lights(active_effects.size());
    for(size_t ctrl_idx : shown)
    {
        ControllerTransform* transform = controller_transforms[ctrl_idx].get();
        const bool on_canvas = emitter_canvas && relay_emitter_controllers.count((int)ctrl_idx);
        std::vector<StackLayerOnDevice>& layers = device_layers[ctrl_idx];
        for(size_t effect_idx = 0; effect_idx < active_effects.size(); effect_idx++)
        {
            const RenderEffectSlot& slot = active_effects[effect_idx];
            if(!prepared_grids[effect_idx]
               || !ZoneTargetHasController(zone_manager.get(), slot.zone_index, (int)ctrl_idx)
               || !ShouldApplyStackLayerToController(slot.effect, effect_idx, relay_stack_index,
                                                     relay_layer_effect != nullptr, (int)ctrl_idx))
            {
                continue;
            }
            if(slot.blend_mode == BlendMode::NO_BLEND || slot.blend_mode == BlendMode::REPLACE)
            {
                layers.clear(); /* covers everything below it on this device */
            }
            StackLayerOnDevice layer;
            layer.effect = slot.effect;
            layer.effect_idx = effect_idx;
            layer.blend_mode = slot.blend_mode;
            layer.grid = on_canvas ? emitter_canvas.get() : prepared_grids[effect_idx];
            layer.on_canvas = on_canvas;
            layers.push_back(layer);
        }

        for(StackLayerOnDevice& layer : layers)
        {
            SpatialEffect3D::LightSet& set = (on_canvas ? canvas_lights : room_lights)[layer.effect_idx];
            layer.first_light = set.lights.size();
            const int light_count = (int)transform->led_positions.size();
            for(int light = 0; light < light_count; ++light)
            {
                const LEDPosition3D& led = transform->led_positions[(size_t)light];
                Vector3D p = led.world_position;
                layer.effect->SnapToSampling(p.x, p.y, p.z, *layer.grid);
                set.points.insert(set.points.end(), {p.x, p.y, p.z});
                set.lights.push_back({transform, light, light_count});
            }
        }
    }

    /* All layers ask before the first one takes: they share one trip to the GPU. */
    std::vector<std::vector<RGBColor>> room_colors(active_effects.size());
    std::vector<std::vector<RGBColor>> canvas_colors(active_effects.size());
    for(size_t effect_idx = 0; effect_idx < active_effects.size(); ++effect_idx)
    {
        SpatialEffect3D* effect = active_effects[effect_idx].effect;
        if(!room_lights[effect_idx].lights.empty())
        {
            effect->AskLights(room_lights[effect_idx], effect->FrameTime(effect_time), *prepared_grids[effect_idx], false);
        }
        if(!canvas_lights[effect_idx].lights.empty())
        {
            effect->AskLights(canvas_lights[effect_idx], effect->FrameTime(effect_time), *emitter_canvas, true);
        }
    }
    for(size_t effect_idx = 0; effect_idx < active_effects.size(); ++effect_idx)
    {
        SpatialEffect3D* effect = active_effects[effect_idx].effect;
        if(!room_lights[effect_idx].lights.empty())
        {
            room_colors[effect_idx] = effect->TakeLights(room_lights[effect_idx], false);
        }
        if(!canvas_lights[effect_idx].lights.empty())
        {
            canvas_colors[effect_idx] = effect->TakeLights(canvas_lights[effect_idx], true);
        }
    }

    for(size_t ctrl_idx : shown)
    {
        ControllerTransform* transform = controller_transforms[ctrl_idx].get();
        for(size_t led_pos_idx = 0; led_pos_idx < transform->led_positions.size(); ++led_pos_idx)
        {
            LEDPosition3D& led = transform->led_positions[led_pos_idx];
            /* A virtual controller's LEDs belong to the real devices mapped into it. */
            RGBControllerInterface* controller = transform->controller ? transform->controller : led.controller;
            if(!controller)
            {
                continue;
            }

            RGBColor final_color = ToRGBColor(0, 0, 0);
            for(const StackLayerOnDevice& layer : device_layers[ctrl_idx])
            {
                const Vector3D& p = led.world_position;
                RGBColor color = ToRGBColor(0, 0, 0);
                if(layer.effect->IsPointOnActiveSurface(p.x, p.y, p.z, *layer.grid))
                {
                    color = (layer.on_canvas ? canvas_colors : room_colors)[layer.effect_idx][layer.first_light + led_pos_idx];
                }
                final_color = BlendColors(final_color, layer.effect->PostProcessColorGrid(color), layer.blend_mode);
            }
            led.preview_color = final_color;

            unsigned int led_global_idx = 0;
            if(DeviceLedSender::GlobalLedIndex(controller, led.zone_idx, led.led_idx, &led_global_idx))
            {
                led.preview_color = DeviceLedSender::Set(controller, led_global_idx, final_color);
            }
        }
    }

    /* Every emitter now shows its final colour: light the relay receivers from it. */
    ApplyRoomRelayReceivers(nullptr);

    /* Every device with a staged frame goes to its own sender thread, so their order doesn't matter. */
    DeviceLedSender::FlushRemaining();

    viewport->UpdateColors();
}
