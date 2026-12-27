// SPDX-License-Identifier: GPL-2.0-or-later
/* What a clip on an action's timeline tells its shader, and what movie effects share; in front of the author's text
   (ActionField.cpp). The box (p01) is the room, or the clip's own lights, with the clip's centre in its middle.
   A slider of the .fx file, `slider: aim`, is set_aim, 0..1. */
#define clip_progress u_params[0] /* 0..1 from the clip's start to its end; Reverse runs it backwards */
#define clip_seconds u_params[1]  /* since it started, times its speed; u_time doesn't start again when it loops */
#define clip_length u_params[2]   /* seconds from its start to its end */
#define clip_way vec3(u_params[3], u_params[4], u_params[5]) /* its direction, 1 long: x right, y up, z to the back */
#define clip_low vec3(u_params[6], u_params[7], u_params[8]) /* the room in the box: its floor is clip_low.y */
#define clip_high vec3(u_params[9], u_params[10], u_params[11])

float clipRand(float who, float what) { return vfxHash21(vec2(who, what)); }
vec3 clipRand3(float who, float what) { return vec3(clipRand(who, what), clipRand(who, what + 0.37), clipRand(who, what + 0.71)); }
/* A direction, any as likely as the others. */
vec3 clipAnyWay(float who, float what)
{
    float up = 2.0 * clipRand(who, what) - 1.0;
    float turn = 6.2831853 * clipRand(who, what + 0.53);
    return vec3(sqrt(max(1.0 - up * up, 0.0)) * vec2(cos(turn), sin(turn)), up).xzy;
}
/* One of the lights, r picks which; without any, a place on the walls. */
vec3 clipLight(float r)
{
    if(u_light_count > 0) return vfxLightPlace(r);
    float turn = 6.2831853 * r;
    vec2 way = vec2(cos(turn), sin(turn));
    way /= max(abs(way.x), abs(way.y));
    vec3 there = vec3(0.5 + 0.5 * way.x, fract(r * 7.3), 0.5 + 0.5 * way.y);
    return mix(clip_low, clip_high, there);
}
/* No thinner than this, or it slips between two lights. */
float clipThick(float wanted) { return max(wanted, 0.55 * min(u_light_gap, 0.045)); }
/* 1 on walls, floor and ceiling and where lights are, 0 out in the air: light belongs on things. */
float clipNear(vec3 p01)
{
    vec3 off = min(p01 - clip_low, clip_high - p01) * u_shape.xyz;
    return max(exp(-9.0 * max(min(off.x, min(off.y, off.z)), 0.0)), vfxLightsNear(p01));
}
/* From p to the line a-b, all in one measure. x = how far off, y = where along it, 0..1. */
vec2 clipLine(vec3 p, vec3 a, vec3 b)
{
    vec3 way = b - a;
    float along = clamp(dot(p - a, way) / max(dot(way, way), 1e-6), 0.0, 1.0);
    return vec2(length(p - a - way * along), along);
}
/* What `particles:` drew, from here: those right here, those that pass between here and the middle of the room, and
   their light on walls and things (gain x room). `through` = how much of those that pass between: little for one big thing
   in the middle, which every wall would see. x = light, y = its place on the colours, z = how white hot. */
vec3 clipSwarm(vec3 p01, float gain, float room, float through)
{
    vec3 here = particlesAt(p01);
    vec3 far = particlesLight(p01);
    float near = clipNear(p01);
    vec3 pass = vec3(0.0);
    KEEP_LOOP for(int k = 1; k <= 5; ++k)
    {
        float in_by = 0.17 * float(k);
        vec3 seen = particlesAt(mix(p01, vec3(0.5), in_by));
        /* The strongest counts: added up, a dense swarm would be a flat glow. */
        seen.x *= 1.0 - 0.8 * in_by;
        if(seen.x > pass.x) pass = seen.x * vec3(1.0, seen.yz);
    }
    pass *= near * near * room * through;
    float sum = here.x + pass.x;
    vec2 of_it = (here.x * here.yz + pass.yz) / max(sum, 1e-5);
    float reach = 6.0 * gain * far.x;
    reach = 0.75 * reach / (0.8 + reach) * room * mix(0.04, 1.0, near);
    float light = 3.0 * sum + reach;
    float own = 3.0 * sum / max(light, 1e-4);
    return vec3(light, mix(far.y, of_it.x, own), of_it.y * own * min(3.0 * sum, 1.0));
}
vec3 clipSwarm(vec3 p01, float gain, float room) { return clipSwarm(p01, gain, room, 1.0); }
/* The last line of a volumeMain. `light` adds up without end. */
vec4 clipShow(float light, float place, float hot)
{
    return vec4(1.0 - exp(-max(light, 0.0)), clamp(place, 0.0, 1.0), clamp(hot, 0.0, 1.0), 1.0);
}
