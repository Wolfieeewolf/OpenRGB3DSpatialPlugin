// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionField.h"
#include "ActionScript.h"
#include "FilePaths.h"
#include "SpatialShaderCatalog.h"
#include "ZoneGrid3D.h"
#include "gpu/GpuField.h"

#include <QString>

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

namespace Action::field
{

/* u_params: clip.glsl's own, then the effect's sliders. */
static constexpr int kClipParams = 12;

static filesystem::path g_toolbox;
static ClipOrigin01     g_origin;
/* By effect: two with the same shader can have other sliders. */
static std::unordered_map<std::string, std::unique_ptr<GpuField>> g_fields;

static QString FindShader(const std::string& name)
{
    const std::string file_name = name + ".fs";
    std::error_code ec;
    for(const filesystem::directory_entry& entry : filesystem::recursive_directory_iterator(g_toolbox, ec))
    {
        if(entry.path().filename().u8string() == file_name && entry.is_regular_file(ec))
        {
            return FilePaths::ToQString(entry.path());
        }
    }
    return QString();
}

static GpuField& FieldOf(const std::string& effect_id)
{
    std::unique_ptr<GpuField>& field = g_fields[effect_id];
    if(field)
    {
        return *field;
    }
    field = std::make_unique<GpuField>(GpuField::Kind::Volume);
    const SpatialShaderCatalog::LookFile look = SpatialShaderCatalog::ReadLook(FindShader(script::FieldShader(effect_id)));
    if(look.body.trimmed().isEmpty())
    {
        return *field;
    }
    for(const SpatialShaderCatalog::LookFile::Line& line : look.header)
    {
        if(line.key == QLatin1String("particles"))
        {
            field->SetParticles(line.value.toInt());
        }
    }
    QString start = QString::fromUtf8(EffectGpu::ShaderFile("clip.glsl"));
    int slot = kClipParams;
    for(const script::Slider& slider : script::Sliders(effect_id))
    {
        start += QStringLiteral("#define set_%1 u_params[%2]\n").arg(QString::fromStdString(slider.key)).arg(slot++);
    }
    field->SetBody(start + QStringLiteral("#line 1\n") + look.body, QString::fromStdString(effect_id));
    return *field;
}

bool Uses(const std::string& effect_id)
{
    return !script::FieldShader(effect_id).empty();
}

bool Prepare(const std::string& effect_id)
{
    return FieldOf(effect_id).Prepare(0.0f, nullptr, 0);
}

/** The lights' places for the shader: spread out as they are in the room, whatever shape the box has. */
static void ShowLights(GpuField& field, const Points& points)
{
    const Vector3D& size = points.box.size;
    float sides[3] = {size.x, size.y, size.z};
    std::sort(std::begin(sides), std::end(sides));
    const float usual = std::max(sides[1], 1e-4f);
    const Vector3D shape{std::max(0.25f, size.x / usual), std::max(0.25f, size.y / usual), std::max(0.25f, size.z / usual)};
    std::vector<Vector3D> lights;
    lights.reserve(points.lights);
    for(std::size_t i = 0; i < points.lights; ++i)
    {
        const float* const at = &points.xyz[i * 3u];
        lights.push_back({at[0] * shape.x, at[1] * shape.y, at[2] * shape.z});
    }
    std::vector<Vector3D> spots = SpreadOut(lights);
    for(Vector3D& spot : spots)
    {
        spot = {spot.x / shape.x, spot.y / shape.y, spot.z / shape.z};
    }
    field.SetProportions(shape.x, shape.y, shape.z);
    field.SetLights(spots, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, false);
}

/** How much of its box a clip at its normal size takes up, to fill it from a centre here (0..1). */
static float Reach(float centre)
{
    return 2.0f * std::max(centre, 1.0f - centre);
}

static float FromCentre(float place, float centre)
{
    return 0.5f + (place - centre) / (Reach(centre) * g_origin.size);
}

bool Ask(const Clip& clip, int local_ms, const Points& points, EffectGpu::Output& output, std::vector<unsigned char>* outside)
{
    const std::string effect_id = script::FileId(clip);
    GpuField& field = FieldOf(effect_id);
    const std::size_t count = points.xyz.size() / 3u;
    if(count == 0)
    {
        return false;
    }

    const float origin[3] = {g_origin.ox, g_origin.oy, g_origin.oz};
    Points seen = points;
    if(outside)
    {
        outside->assign(count, 0);
    }
    for(std::size_t i = 0; i < seen.xyz.size(); ++i)
    {
        constexpr float kEdge = 0.501f;
        seen.xyz[i] = FromCentre(seen.xyz[i], origin[i % 3u]);
        if(outside && std::fabs(seen.xyz[i] - 0.5f) > kEdge)
        {
            (*outside)[i / 3u] = 1;
        }
    }
    Vector3D& size = seen.box.size;
    size = {size.x * Reach(origin[0]), size.y * Reach(origin[1]), size.z * Reach(origin[2])};
    ShowLights(field, seen);

    const float speed = std::max(0.05f, clip.speed);
    const float now = (float)std::max(0, GpuAnimMsOr(local_ms)) * 0.001f * speed;
    std::vector<float> params = {
        ClipSpanProgress(clip, local_ms), /* one that plays once must not start over half way */
        (float)std::max(0, local_ms - clip.start_ms) * 0.001f * speed,
        (float)std::max(1, clip.end_ms - clip.start_ms) * 0.001f,
        0.0f, 0.0f, 0.0f
    };
    AxisUnitVector(clip, &params[3], &params[4], &params[5]);
    const float room[6] = {points.box.low.x, points.box.low.y, points.box.low.z,
                           points.box.high.x, points.box.high.y, points.box.high.z};
    for(int i = 0; i < 6; ++i)
    {
        params.push_back(std::clamp(FromCentre(room[i], origin[i % 3]), 0.0f, 1.0f));
    }
    for(const script::Slider& slider : script::Sliders(effect_id))
    {
        params.push_back(SettingOf(clip, slider.key, slider.start) / 100.0f);
    }
    return field.Prepare(now, params.data(), (int)params.size()) && field.Ask(seen.xyz.data(), (int)count, output);
}

void Colour(const Clip& clip, QByteArray* texels)
{
    Clip colours = clip;
    EnsureClipGradient(&colours);
    RGBColor along[256];
    for(int i = 0; i < 256; ++i)
    {
        along[i] = SampleGradient(colours, (float)i / 255.0f);
    }
    unsigned char* const all = reinterpret_cast<unsigned char*>(texels->data());
    for(qsizetype i = 0; i + 3 < texels->size(); i += 4)
    {
        const int light = all[i];
        const int hot   = all[i + 2];
        const RGBColor colour = along[all[i + 1]];
        const int rgb[3] = {(int)RGBGetRValue(colour), (int)RGBGetGValue(colour), (int)RGBGetBValue(colour)};
        for(int c = 0; c < 3; ++c)
        {
            all[i + c] = (unsigned char)((rgb[c] * (255 - hot) + 255 * hot) * light / (255 * 255));
        }
    }
}

void SetOrigin(const ClipOrigin01& origin)
{
    g_origin.ox = std::clamp(origin.ox, 0.0f, 1.0f);
    g_origin.oy = std::clamp(origin.oy, 0.0f, 1.0f);
    g_origin.oz = std::clamp(origin.oz, 0.0f, 1.0f);
    g_origin.size = std::clamp(origin.size, 0.05f, 2.0f);
}

void SetToolbox(const filesystem::path& dir)
{
    g_toolbox = dir;
    g_fields.clear();
}

} // namespace Action::field
