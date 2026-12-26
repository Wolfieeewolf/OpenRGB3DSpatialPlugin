// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: Minecraft (see layer.glsl). What u_own holds is listed at MinecraftGame::FillLayer. */
#define u_mc u_own
#ifdef LIGHTS
/* Lights: u_atlas says which entry of the game's colour list a texel has; most have none. */
TEXTURE(5) sampler2D u_colors;
vec4 mcTexel(ivec2 at)
{
    vec4 entry = texelFetch(u_atlas, at, 0);
    if(entry.a < 0.5) return vec4(0.0);
    ivec3 bytes = ivec3(entry.rgb * 255.0 + 0.5);
    return LIST(u_colors, bytes.x + bytes.y * 256 + bytes.z * 65536);
}
#else
vec4 mcTexel(ivec2 at) { return texelFetch(u_atlas, at, 0); }
#endif

/* How lit a bar is here; -1: this place has no bar. */
float mcStripBr(vec3 world, float fill_end, float total_slots)
{
    int flags = int(u_mc[0].x + 0.5);
    /* Along the device's own lights: light x of y. */
    vec4 light = LIGHT_OR(vec4(0.0));
    if(total_slots >= 0.01 && (flags & 8) != 0 && light.y > 0.0)
    {
        float at = (flags & 2) != 0 ? light.y - 1.0 - light.x : light.x;
        float width = total_slots / light.y;
        return clamp((fill_end - at * width) / width, 0.0, 1.0);
    }
    if(total_slots < 0.01 || (flags & 1) == 0) return -1.0;
    int axis = int(u_mc[0].y + 0.5);
    float lo = (axis == 1) ? u_layer.room_min.x : (axis == 2) ? u_layer.room_min.y : u_layer.room_min.z;
    float hi = (axis == 1) ? u_layer.room_max.x : (axis == 2) ? u_layer.room_max.y : u_layer.room_max.z;
    float p = (axis == 1) ? world.x : (axis == 2) ? world.y : world.z;
    float span = hi - lo;
    float u = (span < 1e-6) ? 0.5 : clamp((p - lo) / span, 0.0, 1.0);
    if((flags & 2) != 0) u = 1.0 - u;
    float center = (total_slots <= 1.0) ? 0.5 * total_slots : 0.5 + u * (total_slots - 1.0);
    float overlap = max(0.0, min(center + 0.5, fill_end) - max(center - 0.5, 0.0));
    return clamp(overlap, 0.0, 1.0);
}

/* How much of what the game shows in a light's direction belongs at the light itself, 1 block = 1 m:
   all of it where the block is as close as the light, less the further behind the light it is. In front
   of the distant view and the sky there is only air; they show up at the ceiling.
   code: the mod's distance, blocks x 8 / 255. */
float mcAtLight(float code, float light_blocks, float height)
{
    float gap = max(0.0, code * 255.0 / 8.0 - light_blocks - 0.5) / 3.0;
    float near = 1.0 / (1.0 + gap * gap);
    float span = u_layer.room_max.y - u_mc[15].y;
    float up = span > 1e-4 ? smoothstep(0.3, 0.9, (height - u_mc[15].y) / span) : step(0.0, height - u_mc[15].y);
    return mix(1.0, max(near, up), u_mc[18].z);
}

bool mcRoomSample(vec3 world, out vec3 rgb)
{
    rgb = vec3(0.0);
    if(u_mc[16].z < 0.5) return false;
    float sc = u_mc[16].x;
    int S = max(int(u_mc[16].y + 0.5), 1);
    vec3 d = vec3((world.x - u_mc[15].x) * sc, (world.y - u_mc[15].y) * sc, (u_mc[15].z - world.z) * sc);
    /* Facing: room forward turned toward the chosen display (RoomSampleFrameProtocol::ApplyHeading). */
    float hd = radians(u_mc[18].x);
    if(hd != 0.0)
    {
        float ch = cos(hd);
        float sh = sin(hd);
        d = vec3(d.x * ch - d.z * sh, d.y, d.x * sh + d.z * ch);
    }
    float len = length(d);
    if(len <= 1e-5) return false;
    d /= len;
    /* RoomSampleFrameProtocol::DirectionToCubemapUv */
    vec3 a = abs(d);
    int face;
    float u;
    float v;
    if(a.x >= a.y && a.x >= a.z)
    {
        if(d.x >= 0.0) { face = 0; u = 0.5 + (-d.z / a.x) * 0.5; v = 0.5 + (-d.y / a.x) * 0.5; }
        else           { face = 1; u = 0.5 + ( d.z / a.x) * 0.5; v = 0.5 + (-d.y / a.x) * 0.5; }
    }
    else if(a.y >= a.x && a.y >= a.z)
    {
        if(d.y >= 0.0) { face = 2; u = 0.5 + (d.x / a.y) * 0.5; v = 0.5 + ( d.z / a.y) * 0.5; }
        else           { face = 3; u = 0.5 + (d.x / a.y) * 0.5; v = 0.5 + (-d.z / a.y) * 0.5; }
    }
    else
    {
        if(d.z >= 0.0) { face = 4; u = 0.5 + ( d.x / a.z) * 0.5; v = 0.5 + (-d.y / a.z) * 0.5; }
        else           { face = 5; u = 0.5 + (-d.x / a.z) * 0.5; v = 0.5 + (-d.y / a.z) * 0.5; }
    }
    /* Nearest texel; the neighbour search (rings 1..3) only matters when that texel is empty. */
    int iu0 = clamp(int(clamp(u, 0.0, 1.0) * float(S)), 0, S - 1);
    int iv0 = clamp(int(clamp(v, 0.0, 1.0) * float(S)), 0, S - 1);
    vec4 t = mcTexel(ivec2(iu0, face * S + iv0));
    if(t.a > 0.02) { rgb = t.rgb * mcAtLight(t.a, len, world.y); return true; }
    KEEP_LOOP for(int r = 1; r <= 3; ++r)
    {
        KEEP_LOOP for(int dv = -r; dv <= r; ++dv)
        {
            KEEP_LOOP for(int du = -r; du <= r; ++du)
            {
                if(max(abs(du), abs(dv)) != r) continue;
                int iu = iu0 + du;
                int iv = iv0 + dv;
                if(iu < 0 || iv < 0 || iu >= S || iv >= S) continue;
                t = mcTexel(ivec2(iu, face * S + iv));
                if(t.a > 0.02) { rgb = t.rgb * mcAtLight(t.a, len, world.y); return true; }
            }
        }
    }
    return false;
}

/* Pale colours back to their full colour, as bright as before: an LED shows the game's pale blue sky as
   white. Grey and white stay as they are. */
vec3 mcBoost(vec3 c, float amount)
{
    float hi = max(c.r, max(c.g, c.b));
    vec3 less = c - amount * min(c.r, min(c.g, c.b));
    float less_hi = max(less.r, max(less.g, less.b));
    return less_hi > 1e-4 ? less * (hi / less_hi) : c;
}

vec3 layerColor(vec3 world, vec3 p01)
{
    int flags = int(u_mc[0].x + 0.5);
    int health_mode = int(u_mc[0].z + 0.5);
    vec3 col = vec3(0.0);
    if(health_mode == 1)
    {
        col = u_mc[1].xyz;
    }
    else if(health_mode == 2)
    {
        float br = mcStripBr(world, u_mc[3].x, u_mc[3].y);
        if(br < 0.0) col = u_mc[1].xyz;
        else col = (br > 1e-3) ? u_mc[2].xyz * br : vec3(0.0);
    }
    KEEP_LOOP for(int k = 0; k < 3; ++k)
    {
        vec3 p = u_mc[7 + k].xyz;
        if(p.z < 0.5) continue;
        float m = p.x;
        if(p.y > 0.5)
        {
            float br = mcStripBr(world, u_mc[10 + k].x, u_mc[10 + k].y);
            m = (br < 0.0) ? m : clamp(br * m, 0.0, 1.0);
        }
        col = mix(col, u_mc[4 + k].xyz, m);
    }
    vec3 room;
    if(mcRoomSample(world, room))
    {
        col = mcBoost(room, u_mc[18].y);
    }
    float flash = u_mc[13].x;
    if(flash > 0.0)
    {
        float factor = 1.0;
        if((flags & 4) != 0)
        {
            vec3 o = world - u_mc[17].xyz;
            float ol = length(o);
            if(ol > 1e-6)
            {
                float align = clamp(dot(o / ol, u_mc[14].xyz), -1.0, 1.0);
                float shaped = pow(clamp(0.5 * (align + 1.0), 0.0, 1.0), u_mc[13].z);
                factor = (1.0 - u_mc[13].y) + u_mc[13].y * (0.10 + 0.90 * shaped);
            }
        }
        col = mix(col, vec3(1.0, 0.0, 0.0), clamp(flash * factor, 0.0, 1.0));
    }
    return col * u_layer.brightness;
}
