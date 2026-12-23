// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: the lighting a game sends through a wrapper (see layer.glsl). u_atlas has the pictures
   the game sent, one device's below the other's. What u_own holds is listed at
   GameWrapperCapture::FillLayer; what a light brings, at GameWrapperCapture::DescribeLights. */
#define kWash 1
#define kCue 2
#define kAmbx 3
#define kLightFx 4
#define kDevices 5

vec3 gwCell(int row0, int row, int col) { return texelFetch(u_atlas, ivec2(col, row0 + row), 0).rgb; }

/* Which parts of the room this place is in, against the parts a source plays on. */
bool gwPlaysHere(int parts, vec3 at)
{
    return (parts & 1) != 0
        || ((parts & 2) != 0 && at.y >= 0.28 && at.y <= 0.72) /* desk */
        || ((parts & 4) != 0 && at.y < 0.33)                  /* floor */
        || ((parts & 8) != 0 && at.y > 0.66)                  /* ceiling */
        || ((parts & 16) != 0 && at.x < 0.45)                 /* left */
        || ((parts & 32) != 0 && at.x > 0.55);                /* right */
}

/* Lower, middle and upper third, blended where they meet. */
vec3 gwThirds(float at)
{
    float low = 1.0 - smoothstep(0.25, 0.42, at);
    float high = smoothstep(0.58, 0.75, at);
    return vec3(low, max(0.0, 1.0 - low - high), high);
}

/* One of the nine places around the seat, in the light's height. */
vec3 gwCompass(int row0, int place, vec3 height)
{
    int row = place / 3;
    int col = place - row * 3;
    return gwCell(row0, row, col) * height.z + gwCell(row0, 3 + row, col) * height.y + gwCell(row0, 6 + row, col) * height.x;
}

/* amBX: eight wedges around the spatial anchor and one in the middle, at three heights. */
vec3 gwAmbx(int row0, vec3 world, float height01, float pin)
{
    vec3 height = gwThirds(height01);
    if(pin >= 0.0) return gwCompass(row0, int(pin + 0.5), height);
    vec3 d = world - u_layer.origin.xyz;
    vec3 before = max(u_layer.origin.xyz - u_layer.room_min.xyz, vec3(1e-4));
    vec3 after = max(u_layer.room_max.xyz - u_layer.origin.xyz, vec3(1e-4));
    float east = d.x <= 0.0 ? d.x / before.x : d.x / after.x;
    float north = d.z <= 0.0 ? -d.z / before.z : -d.z / after.z;
    float radius = length(vec2(east, north));
    vec3 around = vec3(0.0);
    if(radius > 1e-4)
    {
        /* Clockwise from north; the cells run NW N NE, W C E, SW S SE. */
        int kPlace[8] = int[8](1, 2, 5, 8, 7, 6, 3, 0);
        float wedge = mod(atan(east, north) / 0.785398163397 + 8.0, 8.0);
        int first = int(floor(wedge)) & 7;
        around = mix(gwCompass(row0, kPlace[first], height), gwCompass(row0, kPlace[(first + 1) & 7], height),
                     smoothstep(0.35, 0.65, fract(wedge)));
    }
    return mix(around, gwCompass(row0, 4, height), 1.0 - smoothstep(0.12, 0.30, radius));
}

/* LightFX: left / centre / right, lower / middle / upper, front (nearest you) / middle / rear.
   pin: depth * 9 + height * 3 + side. */
vec3 gwLightFx(int row0, vec3 at, float pin)
{
    if(pin >= 0.0)
    {
        int p = int(pin + 0.5);
        int depth = p / 9;
        int height = (p - depth * 9) / 3;
        return gwCell(row0, (2 - height) * 3 + 2 - depth, p - depth * 9 - height * 3);
    }
    vec3 side = gwThirds(at.x);
    vec3 height = gwThirds(at.y);
    vec3 depth = gwThirds(1.0 - at.z); /* z grows from the wall ahead towards you */
    vec3 c = vec3(0.0);
    KEEP_LOOP for(int i = 0; i < 9; ++i)
    {
        int h = i / 3;
        int d = i - h * 3;
        int row = (2 - h) * 3 + 2 - d;
        c += (gwCell(row0, row, 0) * side.x + gwCell(row0, row, 1) * side.y + gwCell(row0, row, 2) * side.z)
           * height[h] * depth[d];
    }
    return c;
}

/* How much of a named game moment (iCUE) shows here. */
float gwCue(vec3 at)
{
    vec4 how = u_own[2]; /* where: 0 all, 1 edges, 2 bar, 3 centre; sweeping; how far along; sparkle's clock */
    float amount = 1.0;
    int where = int(how.x + 0.5);
    if(where == 0 && how.y > 0.5) amount = clamp(1.0 - abs(at.x - how.z) * 2.5, 0.15, 1.0);
    else if(where == 1)
    {
        vec2 rim = 1.0 - min(at.xz, 1.0 - at.xz) * 2.0;
        amount = clamp(max(rim.x, rim.y), 0.12, 1.0);
    }
    else if(where == 2) amount = clamp(1.0 - abs(at.y - 0.5) * 3.5, 0.1, 1.0);
    else if(where == 3) amount = clamp(1.0 - length(at - 0.5) * 2.2, 0.08, 1.0);
    if(how.w >= 0.0)
    {
        /* Two of the clock's steps blended: a soft twinkle, never a flicker. */
        uvec3 q = uvec3(at * 97.0 + 0.5) * uvec3(374761393u, 668265263u, 1274126177u);
        uint cell = q.x ^ q.y ^ q.z;
        uint tick = uint(how.w);
        float now = float(((cell ^ (tick * 2246822519u)) >> 9u) & 255u);
        float next = float(((cell ^ ((tick + 1u) * 2246822519u)) >> 9u) & 255u);
        amount *= 0.35 + mix(now, next, smoothstep(0.0, 1.0, fract(how.w))) / 255.0 * 0.65;
    }
    return amount;
}

vec3 gwColor(vec3 world)
{
    int mode = int(u_own[0].x + 0.5);
    int count = int(u_own[0].y + 0.5);
    vec3 room = (world - u_layer.room_min.xyz) / max(u_layer.room_max.xyz - u_layer.room_min.xyz, vec3(1e-6));
    /* Room parts are counted from the spatial anchor's height. */
    vec3 at = clamp(vec3(room.x, clamp(room.y, 0.0, 1.0) - u_own[0].w + 0.5, room.z), 0.0, 1.0);
    room = clamp(room, 0.0, 1.0);

    if(mode == kAmbx || mode == kLightFx)
    {
        vec4 light = LIGHT_OR(vec4(0.0, 0.0, -1.0, 1.0));
        vec3 c = vec3(0.0);
        KEEP_LOOP for(int i = 0; i < count; ++i)
        {
            vec4 source = u_own[4 + i * 3];
            int row0 = int(source.x + 0.5);
            vec3 one = source.y < 0.5 ? u_own[5 + i * 3].rgb
                     : mode == kAmbx ? gwAmbx(row0, world, room.y, light.z) : gwLightFx(row0, room, light.z);
            c = max(c, clamp(one, 0.0, 1.0) * light.w);
        }
        return c;
    }

    vec4 light = LIGHT_OR(vec4(0.5, 0.5, 0.0, 0.0));
    int chosen = int(light.z + 0.5); /* a bit for each source that plays on this very device */
    vec3 c = vec3(0.0);
    bool any = false;
    KEEP_LOOP for(int i = 0; i < count; ++i)
    {
        vec4 source = u_own[4 + i * 3]; /* first row, rows, columns, room parts */
        bool own = ((chosen >> i) & 1) != 0;
        if(!own && !gwPlaysHere(int(source.w + 0.5), at)) continue;
        vec3 one;
        if(!own) one = u_own[6 + i * 3].rgb;
        else if(source.y < 0.5) one = u_own[5 + i * 3].rgb;
        else
        {
            ivec2 cell = ivec2(light.xy * (source.zy - 1.0) + 0.5);
            one = gwCell(int(source.x + 0.5), cell.y, cell.x);
        }
        if(!any) c = one;
        else if(u_own[0].z > 0.5) c = max(c, one);
        any = true;
    }
    if(any && mode == kCue) c = clamp(u_own[1].rgb * min(u_own[1].w * gwCue(at), 1.5), 0.0, 1.0);
    return c;
}

vec3 layerColor(vec3 world, vec3 p01)
{
    return gwColor(world) * u_layer.brightness;
}
