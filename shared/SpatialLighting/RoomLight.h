// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* One room-light engine for the whole plugin: how lit LEDs light the room.

   Shared by the viewport's "Real light" overlay and Emitter + relay receivers (the real LEDs
   behind a TV, under a desk, ...), so what the overlay shows is what the receivers get:
     - LEDs are grouped into lights by position (BuildLights); LEDs on a device with its own
       light blocker housing stay one light each.
     - Every light casts a ray map (RayMapCache): how far its light gets in each of 216
       directions. Its own housing stops a ray at once; display planes, props and other
       devices' housings stop it where they stand.
     - Light falls off as 1 / distance squared, is summed in linear light and tone-mapped
       keeping its hue.
   The last two are resources/shaders/room_light.glsl. Here: pure maths and caching; the room's
   blockers come in through callbacks (RoomLightScene). */

#include "RGBController.h"
#include "LEDPosition3D.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace RoomLight
{

/** Run fn(begin, end) over [0, count) on Qt's shared thread pool, with the calling thread doing
    one range itself; all on the calling thread when `work` is small. A range that throws is run
    again on the calling thread, so a worker error never takes the app down. */
void Parallel(std::size_t count, std::size_t work, const std::function<void(std::size_t, std::size_t)>& fn);

/* Ray map: per light, how far its light gets in each of kRayMapSize directions (0 = it does
   not get out at all). Directions are the cells of a cube around the light: 6 faces of
   kRayMapRes x kRayMapRes. Face f = axis (f / 2: x, y, z) and sign (f % 2: +, -); on a face the
   two other axes, in x, y, z order, give s and t in -1..1. room_light.glsl uses the same
   layout (keep them in step). */
constexpr int kRayMapRes = 6;
constexpr int kRayMapSize = 6 * kRayMapRes * kRayMapRes;

/** Unit direction through the centre of ray map cell `index`. */
inline Vector3D RayMapDirection(int index)
{
    const int face = index / (kRayMapRes * kRayMapRes);
    const int cell = index % (kRayMapRes * kRayMapRes);
    const int u = cell % kRayMapRes;
    const int v = cell / kRayMapRes;
    const float s = ((float)u + 0.5f) / (float)kRayMapRes * 2.0f - 1.0f;
    const float t = ((float)v + 0.5f) / (float)kRayMapRes * 2.0f - 1.0f;
    const int axis = face / 2;
    const float sign = (face % 2 == 0) ? 1.0f : -1.0f;
    float d[3] = {0.0f, 0.0f, 0.0f};
    d[axis] = sign;
    d[axis == 0 ? 1 : 0] = s;
    d[axis == 2 ? 1 : 2] = t;
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return {d[0] / l, d[1] / l, d[2] / l};
}

/** One light, fixed by position (so its ray map can be cached). */
struct Light
{
    std::uint64_t key = 0;
    Vector3D pos{0.0f, 0.0f, 0.0f};
    int owner = -1;
};

/** Group LEDs into lights: LEDs with housed[i] set are one light each; the rest share cells
    `cell` across (per owner). The cell grows only if the count would pass max_lights.
    led_light[i] = the light LED i belongs to. Keys depend only on position and owner, so the
    same LEDs make the same lights wherever this is called. */
void BuildLights(const std::vector<Vector3D>& pos,
                 const std::vector<int>& owner,
                 const std::vector<char>& housed,
                 const std::vector<int>& led_id,
                 float cell,
                 int max_lights,
                 std::vector<Light>& lights,
                 std::vector<int>& led_light);

/** Blocker tests for ray casting: the light's own housing (from = the light, owner = its
    device) and the rest of the room. */
using RayTestFn = std::function<bool(const Vector3D& from, int owner, const Vector3D& to)>;

/** Ray maps of lights, cached across frames and shared by everyone in the plugin. Begin()
    with the room's blocker signature drops stale maps; Ensure() casts maps for lights that are
    new or have moved (on worker threads) and returns one depth array per light. */
class RayMapCache
{
public:
    void Begin(std::uint64_t scene_signature, float max_dist);
    void Ensure(const std::vector<Light>& lights,
                const RayTestFn& own_housing,
                const RayTestFn& scene,
                std::vector<const float*>& out);

private:
    struct Entry
    {
        Vector3D pos{0.0f, 0.0f, 0.0f};
        int owner = -1;
        float depth[kRayMapSize];
    };
    std::uint64_t signature_ = 0;
    float max_dist_ = 0.0f;
    std::unordered_map<std::uint64_t, Entry> maps_;
};

/** The plugin's one ray map cache (GUI thread). */
RayMapCache& SharedRayMaps();

} // namespace RoomLight
