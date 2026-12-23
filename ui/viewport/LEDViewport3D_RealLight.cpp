// SPDX-License-Identifier: GPL-2.0-or-later
/* Room-grid "Real light" overlay: the room as the lights would actually light it.
   Built from the colour every LED is showing right now (whatever drives it: the effect
   stack, the Action Editor's stacked lanes and blends, triggers, Movie Sync), so it always
   matches the hardware.

   The lights and their ray maps come from the shared light engine (RoomLight /
   RoomLightScene, also used by Emitter + relay receivers): each light knows how far its light
   gets in every direction, so housings shape it and blockers cast shadows. The GPU lights each
   grid point only where the ray towards it got that far. */

#include "LEDViewport3D.h"
#include "GridSpaceUtils.h"

#include <algorithm>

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

void LEDViewport3D::SetRealLightReachMm(float mm)
{
    real_light_reach_mm_ = std::clamp(mm, 50.0f, 10000.0f);
    update();
}

void LEDViewport3D::fillRealLightGridColors()
{
    LightGridBlock block = {};
    if(controller_transforms)
    {
        const std::vector<float> colors_before = real_lights_.Colors();
        real_lights_.Update(*controller_transforms, nullptr,
                            RoomLightScene::SharedBlockers(controller_transforms, grid_scale_mm), grid_scale_mm);
        block.light_count = real_lights_.Count();
        if(block.light_count > 0
           && (!real_light_shapes_.IsValid() || real_light_shapes_revision_ != real_lights_.ShapesRevision()))
        {
            real_light_shapes_revision_ = real_lights_.ShapesRevision();
            renderer_.Upload(real_light_shapes_, ViewportRenderer::PixelFormat::Rgba32F,
                             RoomLightScene::ShownLights::kShapeTexels, block.light_count, real_lights_.Shapes().data());
            grid_colors_stale_ = true;
        }
        if(block.light_count > 0 && (!real_light_colors_.IsValid() || real_lights_.Colors() != colors_before))
        {
            renderer_.Upload(real_light_colors_, ViewportRenderer::PixelFormat::Rgba32F, block.light_count, 1,
                             real_lights_.Colors().data());
            grid_colors_stale_ = true;
        }
    }
    block.reach = std::max(0.05f, MMToGridUnits(real_light_reach_mm_, grid_scale_mm));
    block.exposure = 1.4f * std::max(0.05f, room_grid_brightness) * room_exposure_;
    block.floor = 0.02f;

    if(gridColorsOutdated(&block, sizeof(block)))
    {
        renderer_.FillGridColors(ViewportRenderer::GridShader::Light, grid_colors_, kGridColumns, grid_rows_, &block,
                                 sizeof(block), {&grid_points_, &real_light_shapes_, &real_light_colors_});
    }
}
