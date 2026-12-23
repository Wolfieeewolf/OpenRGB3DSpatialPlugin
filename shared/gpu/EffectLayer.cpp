// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectLayer.h"
#include "GpuSupport.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

static_assert(sizeof(EffectLayer::Values::Layer) == 352, "must match layer.glsl");
static_assert(sizeof(EffectLayer::Values::Screen) == 1200, "must match layer.glsl");

namespace EffectLayer
{
static void Copy3(float (&out)[4], const float (&in)[3])
{
    std::copy(in, in + 3, out);
}

static void CopyMat3(float (&out)[3][4], const float (&in)[9])
{
    for(int c = 0; c < 3; ++c)
    {
        std::copy(in + c * 3, in + c * 3 + 3, out[c]);
    }
}

const char* ShaderName(int kind)
{
    /* Same order as GpuRoomGridOverlayLayer::Kind. */
    static const char* const kNames[GpuRoomGridOverlayLayer::kKinds] = {
        "layers/volume.frag",    "layers/frame.frag",        "layers/screen_mirror.frag",
        "layers/reactive.frag",  "layers/minecraft.frag",    "layers/game_wrapper.frag",
    };
    return kind >= 0 && kind < GpuRoomGridOverlayLayer::kKinds ? kNames[kind] : nullptr;
}

static Values::Layer LayerValues(const GpuRoomGridOverlayLayer& layer)
{
    Values::Layer b = {};
    b.projection     = layer.projection;
    b.blend          = layer.blend_mode;
    b.finish         = layer.finish_mode;
    b.place          = layer.place;
    b.volume_tools   = layer.volume_tools ? 1 : 0;
    b.volume_shape   = layer.volume_shape;
    b.atlas_n        = layer.atlas_n;
    b.rainbow        = layer.rainbow ? 1 : 0;
    b.depth_shade    = layer.depth_shade ? 1 : 0;
    b.material_rich  = layer.material_rich;
    b.palette_count  = std::min(layer.palette_count, GpuRoomGridOverlayLayer::kMaxPalette);
    b.brightness     = layer.brightness;
    b.hue_scroll     = layer.hue_scroll_deg;
    b.hue_shift      = layer.hue_shift_deg;
    b.sat_mul        = layer.sat_mul;
    b.pat_on         = layer.pattern_on ? 1 : 0;
    b.pat_mode       = layer.pattern_unfold;
    b.pat_color_from = layer.pattern_color_from;
    b.pat_rich       = layer.pattern_material_rich;
    b.pat_dir        = layer.pattern_dir_deg;
    b.pat_feature    = layer.pattern_feature;
    b.pat_phase      = layer.pattern_phase_s01;
    Copy3(b.origin, layer.origin);
    Copy3(b.half_ext, layer.half_ext);
    Copy3(b.room_min, layer.room_min);
    Copy3(b.room_max, layer.room_max);
    const float shear[3] = {layer.shear_xy, layer.shear_xz, layer.shear_yz};
    Copy3(b.shear, shear);
    CopyMat3(b.rot, layer.rot_inv);
    for(int i = 0; i < b.palette_count; ++i)
    {
        Copy3(b.palette[i], layer.palette[i]);
    }
    return b;
}

static Values::Screen ScreenValues(const GpuRoomGridOverlayLayer::ScreenPlane& p)
{
    Values::Screen b = {};
    b.frame_w           = p.frame_w;
    b.frame_h           = p.frame_h;
    b.row0              = p.row0;
    b.zone_count        = p.zone_count;
    b.max_mm            = p.max_mm;
    b.coverage          = p.coverage;
    b.softness          = p.softness;
    b.curve             = p.curve;
    b.brightness        = p.brightness;
    b.threshold         = p.threshold;
    b.white_rolloff     = p.white_rolloff;
    b.white_rolloff_max = p.white_rolloff_max;
    b.vibrance          = p.vibrance;
    b.inverted          = p.inverted ? 1 : 0;
    b.half_size[0]      = p.half_w;
    b.half_size[1]      = p.half_h;
    Copy3(b.pos, p.pos);
    Copy3(b.inv_scale, p.inv_scale);
    Copy3(b.gain, p.gain);
    std::memcpy(b.crop, p.crop, sizeof(b.crop));
    std::memcpy(b.zones, p.zones, sizeof(b.zones));
    CopyMat3(b.rot, p.rot);
    return b;
}

Values ValuesOf(const GpuRoomGridOverlayLayer& layer)
{
    Values v = {};
    v.layer        = LayerValues(layer);
    v.screen_count = std::min((int)layer.screen_planes.size(), GpuRoomGridOverlayLayer::kMaxScreenPlanes);
    for(int k = 0; k < v.screen_count; ++k)
    {
        v.screens[k] = ScreenValues(layer.screen_planes[(std::size_t)k]);
    }
    std::memcpy(v.own, layer.own, sizeof(v.own));
    v.wave_count      = layer.data_rows;
    v.wave_cycles     = layer.reactive_cycles;
    v.grid_scale_mm   = layer.grid_scale_mm;
    v.grid_brightness = 1.0f;
    return v;
}

std::vector<float> PatternTexels(const GpuRoomGridOverlayLayer& layer)
{
    /* Row 0 = strip value, row 1 = palette. Floats keep full colour precision while blending. */
    constexpr std::size_t n = GpuRoomGridOverlayLayer::kPatternWidth;
    std::vector<float> texels(n * 2u * 4u, 0.0f);
    for(std::size_t x = 0; x < n; ++x)
    {
        texels[x * 4u] = layer.pattern_strip[x];
        std::copy(layer.pattern_lut[x], layer.pattern_lut[x] + 3, &texels[(n + x) * 4u]);
    }
    return texels;
}

static std::shared_ptr<EffectGpu::Shader> LightsShader(int kind)
{
    static std::array<std::shared_ptr<EffectGpu::Shader>, GpuRoomGridOverlayLayer::kKinds> shaders;
    const char* const name = ShaderName(kind);
    if(!name)
    {
        return nullptr;
    }
    std::shared_ptr<EffectGpu::Shader>& shader = shaders[(std::size_t)kind];
    if(!shader)
    {
        shader = EffectGpu::MakeShader("#define LIGHTS\n" + GpuSupport::ShaderFile(QStringLiteral("layers/layer.glsl"))
                                           + GpuSupport::ShaderFile(QLatin1String(name)),
                                       QLatin1String(name));
    }
    return shader;
}

static EffectGpu::InputRef MakePicture(int width, int height, bool floats, const void* pixels, std::size_t have)
{
    const std::size_t size = (std::size_t)std::max(0, width) * (std::size_t)std::max(0, height) * (floats ? 16u : 4u);
    if(size == 0 || have < size)
    {
        return nullptr;
    }
    std::shared_ptr<EffectGpu::Input> input = std::make_shared<EffectGpu::Input>();
    input->width  = width;
    input->height = height;
    input->floats = floats;
    input->smooth = !floats;
    input->pixels = QByteArray(static_cast<const char*>(pixels), (qsizetype)size);
    return input;
}

static EffectGpu::InputRef PictureOf(const GpuRoomGridOverlayLayer& layer)
{
    if(layer.lights_picture)
    {
        return layer.lights_picture;
    }
    if(layer.kind == GpuRoomGridOverlayLayer::KindReactive)
    {
        return MakePicture(4, layer.data_rows, true, layer.data_f32.data(), layer.data_f32.size() * sizeof(float));
    }
    const bool volume = layer.kind == GpuRoomGridOverlayLayer::KindVolumeAtlas;
    return MakePicture(volume ? layer.atlas_n : layer.tex_w, volume ? layer.atlas_n * layer.atlas_n : layer.tex_h, false,
                       layer.atlas_rgba.data(), layer.atlas_rgba.size());
}

const EffectGpu::InputRef& Lights::List::Update(const std::vector<float>& now, int per_entry)
{
    if(now.empty())
    {
        input.reset();
    }
    else if(!input || each != per_entry || now != numbers)
    {
        const std::size_t step = (std::size_t)per_entry;
        const std::shared_ptr<EffectGpu::Input> list = EffectGpu::MakeList((int)(now.size() / step));
        float* const to = reinterpret_cast<float*>(list->pixels.data());
        for(std::size_t i = 0; i < now.size() / step; ++i)
        {
            std::copy(now.begin() + (std::ptrdiff_t)(i * step), now.begin() + (std::ptrdiff_t)((i + 1) * step), to + i * 4u);
        }
        input   = list;
        numbers = now;
        each    = per_entry;
    }
    return input;
}

void Lights::Ask(const GpuRoomGridOverlayLayer& layer, const std::vector<float>& points, const std::vector<float>& about)
{
    asked_ = 0;
    ready_.clear();
    const std::shared_ptr<EffectGpu::Shader> shader = LightsShader(layer.kind);
    const int count = (int)(points.size() / 3u);
    if(!shader || count < 1)
    {
        return;
    }
    const Values values = ValuesOf(layer);
    EffectGpu::Job job;
    job.shader = shader;
    job.values = QByteArray(reinterpret_cast<const char*>(&values), (qsizetype)sizeof(values));
    job.count  = count;
    job.inputs = {points_.Update(points, 3), about_.Update(about, 4), PictureOf(layer), nullptr, layer.lights_list};
    if(layer.pattern_on)
    {
        const std::vector<float> pattern = PatternTexels(layer);
        job.inputs[3] = MakePicture(GpuRoomGridOverlayLayer::kPatternWidth, 2, true, pattern.data(),
                                    pattern.size() * sizeof(float));
    }
    if(layer.kind != GpuRoomGridOverlayLayer::KindMinecraft)
    {
        job.inputs.pop_back(); /* its shader is the only one with a list */
    }
    if(!layer.lights_first)
    {
        asked_ = output_.Ask(job, (std::uint64_t)count) ? count : 0;
        return;
    }
    EffectGpu::Job first = *layer.lights_first;
    first.inputs[0] = job.inputs[0];
    first.count     = count;
    job.below       = 2; /* u_atlas */
    first.over      = std::make_shared<EffectGpu::Job>(job);
    /* The same key: colours from a moment ago will do. */
    const std::uint64_t key = (std::uint64_t)reinterpret_cast<std::uintptr_t>(first.shader.get()) * 31u + (std::uint64_t)count;
    ready_ = output_.Draw(first, key, false);
    asked_ = ready_.isEmpty() ? 0 : count;
}

QByteArray Lights::Take()
{
    const int count = std::exchange(asked_, 0);
    const QByteArray colors = count < 1 ? QByteArray() : ready_.isEmpty() ? output_.Take() : std::exchange(ready_, QByteArray());
    return colors.size() == (qsizetype)count * 4 ? colors : QByteArray();
}
}
