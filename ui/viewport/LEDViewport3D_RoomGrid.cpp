// SPDX-License-Identifier: GPL-2.0-or-later
/* The room grid overlay: a dot for every grid point, showing what the effects do there (effect
   field) or how the lights would really light the room (Real light, see _RealLight.cpp). */

#include "LEDViewport3D.h"
#include "gpu/EffectLayer.h"

#include <algorithm>
#include <cmath>

static constexpr float kRoomGridOverlayCellEps = 1e-4f;

static int RoomGridOverlayCellCountAlong(float min_v, float max_v)
{
    return std::max(1, (int)std::floor((max_v - min_v) + 1.0f + kRoomGridOverlayCellEps));
}

static int RoomGridOverlaySampleCountAlong(int cell_count, int step)
{
    const int s = std::max(1, step);
    if(cell_count <= 1)
    {
        return 1;
    }
    const int last_cell = cell_count - 1;
    int count = 0;
    for(int c = 0; c <= last_cell; c += s)
    {
        count++;
    }
    const int last_step_cell = (count > 0) ? std::min(last_cell, (count - 1) * s) : 0;
    if(last_step_cell != last_cell)
    {
        count++;
    }
    return std::max(1, count);
}

static int RoomGridOverlaySampleCellIndex(int sample_index, int sample_count, int cell_count, int step)
{
    if(cell_count <= 1 || sample_count <= 1)
    {
        return 0;
    }
    const int last_cell = cell_count - 1;
    const int s = std::max(1, step);

    if(sample_index <= 0)
    {
        return 0;
    }
    if(sample_index >= sample_count - 1)
    {
        return last_cell;
    }

    const int ideal_samples = RoomGridOverlaySampleCountAlong(cell_count, step);
    if(sample_count >= ideal_samples)
    {
        return std::min(last_cell, sample_index * s);
    }

    return (sample_index * last_cell) / std::max(1, sample_count - 1);
}

/** Where the grid points sit along one axis. */
static std::vector<float> RoomGridOverlayAxisPositions(float min_v, float max_v, int sample_count, int step)
{
    const int cells = RoomGridOverlayCellCountAlong(min_v, max_v);
    std::vector<float> positions((size_t)sample_count);
    for(int i = 0; i < sample_count; ++i)
    {
        positions[(size_t)i] = min_v + (float)RoomGridOverlaySampleCellIndex(i, sample_count, cells, step);
    }
    return positions;
}

void LEDViewport3D::SetRoomGridOverlayBounds(float min_x, float max_x, float min_y, float max_y, float min_z, float max_z)
{
    room_grid_overlay_use_bounds = true;
    room_grid_overlay_min_x = min_x;
    room_grid_overlay_max_x = max_x;
    room_grid_overlay_min_y = min_y;
    room_grid_overlay_max_y = max_y;
    room_grid_overlay_min_z = min_z;
    room_grid_overlay_max_z = max_z;
}

void LEDViewport3D::ClearRoomGridOverlayBounds()
{
    room_grid_overlay_use_bounds = false;
}

void LEDViewport3D::SetRoomGridStep(int step)
{
    const int s = std::max(1, std::min(24, step));
    if(room_grid_step == s)
    {
        return;
    }
    room_grid_step = s;
    update();
}

void LEDViewport3D::getRoomGridOverlayExtents(float& min_x, float& max_x, float& min_y, float& max_y, float& min_z,
                                              float& max_z) const
{
    if(room_grid_overlay_use_bounds)
    {
        min_x = room_grid_overlay_min_x;
        max_x = room_grid_overlay_max_x;
        min_y = room_grid_overlay_min_y;
        max_y = room_grid_overlay_max_y;
        min_z = room_grid_overlay_min_z;
        max_z = room_grid_overlay_max_z;
        return;
    }

    const Vector3D extents = GetRoomExtents();
    min_x = 0.0f;
    max_x = extents.x;
    min_y = 0.0f;
    max_y = extents.y;
    min_z = 0.0f;
    max_z = extents.z;
}

void LEDViewport3D::SetRoomGridBrightness(float brightness)
{
    const float b = std::max(0.0f, std::min(1.0f, brightness));
    if(room_grid_brightness == b)
    {
        return;
    }
    room_grid_brightness = b;
    update();
}

void LEDViewport3D::SetRoomGridPointSize(float size)
{
    const float s = std::max(0.5f, std::min(12.0f, size));
    if(room_grid_point_size == s)
    {
        return;
    }
    room_grid_point_size = s;
    update();
}

void LEDViewport3D::SetGpuRoomGridOverlayLayers(std::vector<GpuRoomGridOverlayLayer> layers)
{
    if(layers.size() > (size_t)GpuRoomGridOverlayLayer::kMaxLayers)
    {
        layers.resize((size_t)GpuRoomGridOverlayLayer::kMaxLayers);
    }
    /* Effect frames only hand the layers over; they reach the GPU when the view next draws
       (effect frames run up to 60 a second, the view redraws far less often while busy). */
    pending_overlay_layers_ = std::move(layers);
    overlay_layers_dirty_ = true;
    RedrawForEffects();
}

void LEDViewport3D::ClearGpuRoomGridOverlayLayers()
{
    if(overlay_layers_.empty() && pending_overlay_layers_.empty() && !overlay_layers_dirty_)
    {
        return;
    }
    pending_overlay_layers_.clear();
    overlay_layers_dirty_ = true;
    update();
}

void LEDViewport3D::updateRoomGridPoints()
{
    const int step = std::max(1, room_grid_step);
    float lo[3] = {};
    float hi[3] = {};
    getRoomGridOverlayExtents(lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);

    int n[3] = {};
    for(int axis = 0; axis < 3; ++axis)
    {
        n[axis] = RoomGridOverlaySampleCountAlong(RoomGridOverlayCellCountAlong(lo[axis], hi[axis]), step);
    }
    /* At most about 41 x 41 x 41: as fine as the effects' own pictures. */
    constexpr std::size_t kMaxPoints = 70000u;
    if((std::size_t)n[0] * (std::size_t)n[1] * (std::size_t)n[2] > kMaxPoints)
    {
        const int cap = std::max(1, (int)std::floor(std::cbrt((double)kMaxPoints * 0.98)));
        for(int& count : n)
        {
            count = std::min(count, cap);
        }
    }

    std::vector<float> xs = RoomGridOverlayAxisPositions(lo[0], hi[0], n[0], step);
    std::vector<float> ys = RoomGridOverlayAxisPositions(lo[1], hi[1], n[1], step);
    std::vector<float> zs = RoomGridOverlayAxisPositions(lo[2], hi[2], n[2], step);
    if(grid_points_.IsValid() && xs == grid_xs_ && ys == grid_ys_ && zs == grid_zs_)
    {
        return;
    }
    grid_xs_ = std::move(xs);
    grid_ys_ = std::move(ys);
    grid_zs_ = std::move(zs);

    const std::size_t count = grid_xs_.size() * grid_ys_.size() * grid_zs_.size();
    grid_rows_ = (int)((count + kGridColumns - 1) / kGridColumns);
    std::vector<float> points((std::size_t)grid_rows_ * kGridColumns * 4u, 0.0f);
    float* out = points.data();
    for(float x : grid_xs_)
    {
        for(float y : grid_ys_)
        {
            for(float z : grid_zs_)
            {
                out[0] = x;
                out[1] = y;
                out[2] = z;
                out += 4;
            }
        }
    }
    renderer_.Upload(grid_points_, ViewportRenderer::PixelFormat::Rgba32F, kGridColumns, grid_rows_, points.data());
    grid_colors_stale_ = true;
}

/* Put the newest layers handed over since the last draw on the GPU. */
void LEDViewport3D::uploadPendingOverlayLayers()
{
    if(!overlay_layers_dirty_)
    {
        return;
    }
    overlay_layers_dirty_ = false;
    grid_colors_stale_ = true;
    overlay_layers_.clear();
    for(GpuRoomGridOverlayLayer& layer : pending_overlay_layers_)
    {
        OverlayLayerTextures& textures = overlay_textures_[overlay_layers_.size()];
        if(layer.kind == GpuRoomGridOverlayLayer::KindReactive)
        {
            /* Wave list: 4 texels per wave. */
            const int rows = std::max(1, layer.data_rows);
            layer.data_f32.resize((std::size_t)rows * 16u, 0.0f);
            renderer_.Upload(textures.atlas, ViewportRenderer::PixelFormat::Rgba32F, 4, rows, layer.data_f32.data());
        }
        else
        {
            /* 2D frames (Shader Field frame, Screen Mirror stacked captures) are tex_w x tex_h. */
            const bool volume = layer.kind == GpuRoomGridOverlayLayer::KindVolumeAtlas;
            const int w = volume ? layer.atlas_n : layer.tex_w;
            const int h = volume ? layer.atlas_n * layer.atlas_n : layer.tex_h;
            if(w < (volume ? 2 : 1) || h < 1 || layer.atlas_rgba.size() < (std::size_t)w * (std::size_t)h * 4u)
            {
                continue;
            }
            renderer_.Upload(textures.atlas, ViewportRenderer::PixelFormat::Rgba8, w, h, layer.atlas_rgba.data());
        }
        if(layer.pattern_on)
        {
            renderer_.Upload(textures.pattern, ViewportRenderer::PixelFormat::Rgba8, layer.pattern_n,
                             layer.pattern_n * layer.pattern_n, layer.pattern_rgba.data());
        }
        layer.atlas_rgba = std::vector<unsigned char>();
        layer.data_f32 = std::vector<float>();
        layer.pattern_rgba = std::vector<unsigned char>();
        overlay_layers_.push_back(std::move(layer));
    }
    pending_overlay_layers_.clear();
}

/** True when the grid colours have to be worked out again: other values than last time, or something
 *  on the GPU changed. The caller then does so. */
bool LEDViewport3D::gridColorsOutdated(const void* values, std::size_t size)
{
    const unsigned char* bytes = static_cast<const unsigned char*>(values);
    std::vector<unsigned char> now(bytes, bytes + size);
    if(!grid_colors_stale_ && grid_colors_.IsValid() && now == grid_colors_block_)
    {
        return false;
    }
    grid_colors_block_ = std::move(now);
    grid_colors_stale_ = false;
    return true;
}

/* A pass for each layer, blended over the pass before it. */
void LEDViewport3D::fillEffectGridColors()
{
    float grid_step = 1e-4f; /* the widest */
    for(const std::vector<float>* axis : {&grid_xs_, &grid_ys_, &grid_zs_})
    {
        grid_step = std::max(grid_step,
                             (axis->back() - axis->front()) / (float)std::max<std::size_t>(1, axis->size() - 1));
    }

    std::vector<EffectLayer::Values> passes;
    for(const GpuRoomGridOverlayLayer& layer : overlay_layers_)
    {
        passes.push_back(EffectLayer::ValuesOf(layer));
        /* Reactive rings are thin shells (sigma can be a few % of LED spacing). On a cubic lattice
           only the points along the axes sit exactly on a sphere, so a thin ring reads as an X/Y/Z
           cross. At least about one lattice step wide, the full shell shows. Room grid only. */
        passes.back().wave_min_sigma = 0.75f * grid_step;
    }
    if(passes.empty())
    {
        passes.push_back({}); /* no layers: every point black, plain guide dots */
    }
    passes.front().layer.first = 1;
    passes.back().grid_last = overlay_layers_.empty() ? 1 : 2;
    passes.back().grid_brightness = room_grid_brightness;

    if(!gridColorsOutdated(passes.data(), passes.size() * sizeof(EffectLayer::Values)))
    {
        return;
    }
    for(std::size_t i = 0; i < passes.size(); ++i)
    {
        const ViewportRenderer::GridShader shader = overlay_layers_.empty()
                                                        ? ViewportRenderer::GridShader::LayerFrame
                                                        : (ViewportRenderer::GridShader)overlay_layers_[i].kind;
        const OverlayLayerTextures& textures = overlay_textures_[i];
        std::swap(grid_colors_, grid_colors_below_);
        renderer_.FillGridColors(shader, grid_colors_, kGridColumns, grid_rows_, &passes[i], sizeof(EffectLayer::Values),
                                 {&grid_points_, &grid_colors_below_, &textures.atlas, &textures.pattern});
    }
}

void LEDViewport3D::DrawRoomGridOverlay()
{
    uploadPendingOverlayLayers();
    updateRoomGridPoints();

    ViewportRenderer::Look look;
    look.size = room_grid_point_size;
    if(room_grid_overlay_mode_ == OverlayRealLight)
    {
        fillRealLightGridColors();
        /* Dots read as lit haze and add up where light overlaps, while devices in front still hide
           what is behind them. */
        look.style = ViewportRenderer::Style::Glow;
        look.size = std::clamp(room_grid_point_size * 2.2f, 2.0f, 40.0f);
    }
    else
    {
        fillEffectGridColors();
    }
    const int count = (int)(grid_xs_.size() * grid_ys_.size() * grid_zs_.size());
    renderer_.DrawGrid(grid_points_, grid_colors_, count, look);
}
