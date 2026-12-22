// SPDX-License-Identifier: GPL-2.0-or-later
/* Room-grid "Real light" overlay: the room as the lights would actually light it.
   Built from the colour every LED is showing right now (whatever drives it: the effect
   stack, the Action Editor's stacked lanes and blends, triggers, Movie Sync), so it always
   matches the hardware.

   The lights and their ray maps come from the shared light engine (RoomLight /
   RoomLightScene, also used by Emitter + relay receivers): each light knows how far its light
   gets in every direction, so housings shape it and blockers cast shadows. The GPU lights each
   grid point only where the ray towards it got that far. */

#include "DeviceLedSender.h"
#include "LEDViewport3D.h"
#include "GridSpaceUtils.h"
#include "SpatialLighting/LightOutput.h"
#include "SpatialLighting/RoomLight.h"
#include "SpatialLighting/RoomLightScene.h"

#include <algorithm>
#include <cmath>

static constexpr int kMaxRealLights = 768;
/* Texels per light row: position, linear colour, then the ray map (4 depths per texel). */
static constexpr int kTexelsPerLight = 2 + RoomLight::kRayMapSize / 4;

namespace
{
/* std140, matches the Light block in resources/shaders/viewport/grid_light.frag. */
struct LightGridBlock
{
    int   light_count;
    float reach;
    float exposure;
    float floor;
};
}

/* sRGB byte -> linear light (table: called for every lit LED every frame). */
static const float* SrgbToLinearTable()
{
    static float table[256];
    static bool ready = false;
    if(!ready)
    {
        for(int i = 0; i < 256; ++i)
        {
            const float c = (float)i / 255.0f;
            table[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        ready = true;
    }
    return table;
}

static bool GlobalLedIndex(RGBControllerInterface* c, unsigned int zone, unsigned int led, unsigned int* out)
{
    return DeviceLedSender::GlobalLedIndex(c, zone, led, out);
}


void LEDViewport3D::SetRealLightReachMm(float mm)
{
    real_light_reach_mm_ = std::clamp(mm, 50.0f, 10000.0f);
    update();
}

int LEDViewport3D::buildRealLightTexels()
{
    real_light_texels_.clear();
    if(!controller_transforms)
    {
        return 0;
    }
    const float* lin = SrgbToLinearTable();

    /* Lights and ray maps from the shared engine. */
    RoomLightScene::Leds leds;
    RoomLightScene::CollectLeds(*controller_transforms, nullptr, leds);
    if(leds.pos.empty())
    {
        return 0;
    }
    const RoomLightScene::Blockers& blockers = RoomLightScene::SharedBlockers(controller_transforms, grid_scale_mm);
    std::vector<RoomLight::Light> lights;
    std::vector<int> led_light;
    std::vector<const float*> ray_maps;
    RoomLightScene::BuildLightsWithRayMaps(leds, blockers, grid_scale_mm, kMaxRealLights, lights, led_light, ray_maps);

    /* This frame's colour per light: the LEDs' own colours, scaled by their real output. */
    std::vector<float> colour(lights.size() * 3u, 0.0f);
    for(std::size_t i = 0; i < leds.led.size(); ++i)
    {
        const LEDPosition3D& led = *leds.led[i];
        RGBColor c = led.preview_color;
        unsigned int global = 0;
        if(c == LED_PREVIEW_UNSET && led.controller && GlobalLedIndex(led.controller, led.zone_idx, led.led_idx, &global))
        {
            c = led.controller->GetColor(global);
        }
        const float scale = LightOutput::LedScale((*controller_transforms)[(std::size_t)leds.owner[i]].get(), led);
        float* out = &colour[(std::size_t)led_light[i] * 3u];
        out[0] += lin[RGBGetRValue(c)] * scale;
        out[1] += lin[RGBGetGValue(c)] * scale;
        out[2] += lin[RGBGetBValue(c)] * scale;
    }

    /* Upload lit lights: per row, position, colour and its ray map. */
    const float range = RoomLightScene::RayRange(grid_scale_mm);
    int n = 0;
    real_light_texels_.reserve(lights.size() * (std::size_t)kTexelsPerLight * 4u);
    for(std::size_t k = 0; k < lights.size(); ++k)
    {
        const float* c = &colour[k * 3u];
        if(c[0] + c[1] + c[2] <= 1e-5f)
        {
            continue;
        }
        const RoomLight::Light& l = lights[k];
        const float row[8] = {l.pos.x, l.pos.y, l.pos.z, 1.0f, c[0], c[1], c[2], 1.0f};
        real_light_texels_.insert(real_light_texels_.end(), row, row + 8);
        for(int d = 0; d < RoomLight::kRayMapSize; ++d)
        {
            real_light_texels_.push_back(ray_maps[k] ? ray_maps[k][d] : range);
        }
        ++n;
    }
    return n;
}

void LEDViewport3D::fillRealLightGridColors()
{
    LightGridBlock block = {};
    block.light_count = buildRealLightTexels();
    block.reach = std::max(0.05f, MMToGridUnits(real_light_reach_mm_, grid_scale_mm));
    block.exposure = 1.4f * std::max(0.05f, room_grid_brightness) * room_exposure_;
    block.floor = 0.02f;

    if(block.light_count > 0 && (!real_lights_.IsValid() || real_light_texels_ != real_light_uploaded_))
    {
        renderer_.Upload(real_lights_, ViewportRenderer::PixelFormat::Rgba32F, kTexelsPerLight, block.light_count,
                         real_light_texels_.data());
        std::swap(real_light_uploaded_, real_light_texels_);
        grid_colors_stale_ = true;
    }
    if(gridColorsOutdated(&block, sizeof(block)))
    {
        renderer_.FillGridColors(ViewportRenderer::GridShader::Light, grid_colors_, kGridColumns, grid_rows_, &block,
                                 sizeof(block), {&grid_points_, &real_lights_});
    }
}
