// SPDX-License-Identifier: GPL-2.0-or-later
/* Height bands: floor, middle and ceiling move through the colours each in their own way, and melt into
   one another. Filled in by SpatialEffect3D::FillOverlayBands. */
const int kBands = 32; /* GpuRoomGridOverlayLayer::kBandSlots */

bool bandsOn()
{
    return u_own[kBands + 6].x != 0.0;
}

/* How band b changes the colours: x: how far it shifts them, 1 is once round them all; y: how close
   together they are. r01: the place in the room. */
vec2 bandChange(int b, vec3 r01, float around)
{
    vec4 move = u_own[kBands + b];
    vec4 swirl = u_own[kBands + 3 + b];
    return vec2(move.x + dot(move.yzw, r01) + swirl.x * thereAndBack(2.0 * (around + swirl.y)), swirl.z);
}

/* A point is between two bands: what both do, and how far it is into the second. */
float bandsAt(vec3 world, out vec2 low, out vec2 high)
{
    vec3 size = max(u_layer.room_max.xyz - u_layer.room_min.xyz, vec3(1e-4));
    vec3 r01 = clamp((world - u_layer.room_min.xyz) / size, 0.0, 1.0);
    vec2 d = world.xz - u_layer.origin.xz;
    float around = (abs(d.x) + abs(d.y) < 1e-6) ? 0.0 : atan(d.y, d.x) / 6.2831853;
    float y = 0.5 + worldToLayer(world).y / size.y; /* the anchor is in the middle one */
    int first = (y > 0.54) ? 1 : 0;
    low = bandChange(first, r01, around);
    high = bandChange(first + 1, r01, around);
    return smoothstep(0.0, 1.0, (y - (first == 1 ? 0.68 : 0.20)) / 0.20);
}
