// SPDX-License-Identifier: GPL-2.0-or-later

#include "RelayReceivers.h"

#include <algorithm>

namespace
{
/* std140, matches the Relay block in resources/shaders/effects/relay.frag (after u_run). */
struct RelayBlock
{
    int   light_count;
    int   shadows;
    float reach;
    float core2;
    float exposure;
    float pad[3];
};
}

static bool Same(const Vector3D& a, const Vector3D& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

static bool SameReceiver(const RelayReceivers::Receiver& a, const RelayReceivers::Receiver& b)
{
    return Same(a.at, b.at) && a.owner == b.owner && a.led == b.led && a.housed == b.housed;
}

static EffectGpu::InputRef MakeTable(int width, int height, const std::vector<float>& texels)
{
    std::shared_ptr<EffectGpu::Input> input = std::make_shared<EffectGpu::Input>();
    input->width  = width;
    input->height = height;
    input->floats = true;
    input->pixels = QByteArray(reinterpret_cast<const char*>(texels.data()), (qsizetype)(texels.size() * sizeof(float)));
    return input;
}

void RelayReceivers::UpdateReceivers(const std::vector<Receiver>& receivers, const RoomLightScene::Blockers& blockers,
                                     float grid_scale_mm, const Settings& settings)
{
    if(receivers_input_ && blockers_ == blockers.signature && settings_.shadows == settings.shadows
       && settings_.corner_shade == settings.corner_shade && settings_.corner_span == settings.corner_span
       && Same(settings_.room_center, settings.room_center) && settings_.walls == settings.walls
       && Same(settings_.room_low, settings.room_low) && Same(settings_.room_high, settings.room_high)
       && std::equal(receivers.begin(), receivers.end(), receivers_.begin(), receivers_.end(), SameReceiver))
    {
        return;
    }
    receivers_ = receivers;
    settings_  = settings;
    blockers_  = blockers.signature;

    /* Which ways out of their own devices. */
    std::vector<RoomLight::Light> housed;
    std::vector<int> rows(receivers.size(), -1);
    for(std::size_t i = 0; i < receivers.size() && settings.shadows; ++i)
    {
        if(receivers[i].housed)
        {
            rows[i] = (int)housed.size();
            housed.push_back({((std::uint64_t)(std::uint32_t)receivers[i].owner << 32) | (std::uint32_t)receivers[i].led,
                              receivers[i].at, receivers[i].owner});
        }
    }
    housings_input_.reset();
    if(!housed.empty())
    {
        std::vector<const float*> maps;
        housings_.Begin(blockers.signature, RoomLightScene::RayRange(grid_scale_mm));
        housings_.Ensure(housed, RoomLightScene::OwnHousingTest(blockers), nullptr, maps);
        std::vector<float> texels;
        texels.reserve(maps.size() * (std::size_t)RoomLight::kRayMapSize);
        for(const float* map : maps)
        {
            texels.insert(texels.end(), map, map + RoomLight::kRayMapSize);
        }
        housings_input_ = MakeTable(RoomLight::kRayMapSize / 4, (int)maps.size(), texels);
    }

    std::vector<float> open(receivers.size(), 1.0f);
    if(settings.corner_shade > 0.0f)
    {
        std::vector<SpatialLighting::OccluderQuad> quads = blockers.quads;
        if(settings.walls)
        {
            SpatialLighting::AppendRoomWallOccluders(quads, settings.room_low, settings.room_high);
        }
        RoomLight::Parallel(receivers.size(), receivers.size() * 64u, [&](std::size_t begin, std::size_t end) {
            for(std::size_t i = begin; i < end; ++i)
            {
                const Vector3D& p = receivers[i].at;
                const Vector3D& c = settings.room_center;
                open[i] = SpatialLighting::RoomOpenness({p.x, p.y, p.z}, {c.x, c.y, c.z}, quads, blockers.grids,
                                                        settings.corner_shade, settings.corner_span,
                                                        receivers[i].owner);
            }
        });
    }

    const std::shared_ptr<EffectGpu::Input> list = EffectGpu::MakeList((int)receivers.size() * 2);
    float* to = reinterpret_cast<float*>(list->pixels.data());
    for(std::size_t i = 0; i < receivers.size(); ++i, to += 8)
    {
        const float entry[8] = {receivers[i].at.x, receivers[i].at.y, receivers[i].at.z, open[i], (float)rows[i], 0.0f, 0.0f, 0.0f};
        std::copy(entry, entry + 8, to);
    }
    receivers_input_ = list;
}

QByteArray RelayReceivers::Draw(const RoomLightScene::ShownLights& lights, const std::vector<Receiver>& receivers,
                                const RoomLightScene::Blockers& blockers, float grid_scale_mm, const Settings& settings)
{
    static const std::shared_ptr<EffectGpu::Shader> shader =
        EffectGpu::MakeShader(EffectGpu::ShaderFile("relay.frag"), QStringLiteral("relay.frag"));
    if(receivers.empty() || lights.Count() < 1)
    {
        return QByteArray((qsizetype)receivers.size() * 4, 0);
    }
    UpdateReceivers(receivers, blockers, grid_scale_mm, settings);
    if(!shapes_input_ || shapes_ != lights.ShapesRevision())
    {
        shapes_       = lights.ShapesRevision();
        shapes_input_ = MakeTable(RoomLightScene::ShownLights::kShapeTexels, lights.Count(), lights.Shapes());
    }

    RelayBlock block = {};
    block.light_count = lights.Count();
    block.shadows     = settings.shadows ? 1 : 0;
    block.reach       = settings.reach;
    block.core2       = settings.core2;
    block.exposure    = settings.exposure;
    EffectGpu::Job job;
    job.shader = shader;
    job.values = QByteArray(reinterpret_cast<const char*>(&block), (qsizetype)sizeof(block));
    job.count  = (int)receivers.size();
    job.inputs = {receivers_input_, shapes_input_, MakeTable(lights.Count(), 1, lights.Colors()), housings_input_};
    const QByteArray colors = output_.Draw(job, (std::uint64_t)receivers.size(), true);
    return colors.size() == (qsizetype)receivers.size() * 4 ? colors : QByteArray();
}
