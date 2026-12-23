// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "RoomLightScene.h"
#include "gpu/EffectGpu.h"

#include <QByteArray>

#include <vector>

/** The receivers of one Emitter + relay layer, lit by its emitters on the GPU with the same shader
 *  code as the Real light room grid (resources/shaders/room_light.glsl). */
class RelayReceivers
{
public:
    struct Receiver
    {
        Vector3D at{0.0f, 0.0f, 0.0f};
        int      owner = -1;   /* transform index */
        int      led = 0;      /* on it */
        bool     housed = false; /* only gets light through its own device's openings */
    };
    /** In room grid units. */
    struct Settings
    {
        float    reach = 28.0f;
        float    core2 = 0.09f; /* the lights' soft middle, as a part of the reach, squared */
        float    exposure = 1.4f;
        bool     shadows = false;
        float    corner_shade = 0.0f; /* 0..1: how much darker it gets where things stand close */
        float    corner_span = 1.0f;
        bool     walls = false;       /* they count as well */
        Vector3D room_low{0.0f, 0.0f, 0.0f};
        Vector3D room_high{0.0f, 0.0f, 0.0f};
        Vector3D room_center{0.0f, 0.0f, 0.0f};
    };

    /** RGBA8 display colours, one per receiver. Empty while the shader compiles and when the GPU is no use. */
    QByteArray Draw(const RoomLightScene::ShownLights& lights, const std::vector<Receiver>& receivers,
                    const RoomLightScene::Blockers& blockers, float grid_scale_mm, const Settings& settings);

private:
    /** Worked out again only when a receiver, a blocker or a setting changed. */
    void UpdateReceivers(const std::vector<Receiver>& receivers, const RoomLightScene::Blockers& blockers,
                         float grid_scale_mm, const Settings& settings);

    std::vector<Receiver>  receivers_;
    Settings               settings_;
    std::uint64_t          blockers_ = 0;
    EffectGpu::InputRef    receivers_input_;
    RoomLight::RayMapCache housings_;
    EffectGpu::InputRef    housings_input_;
    unsigned int           shapes_ = 0; /* which of the lights' shapes is in */
    EffectGpu::InputRef    shapes_input_;
    EffectGpu::Output      output_;
};
