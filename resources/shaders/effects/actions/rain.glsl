// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor particles: slanted rain with a splash where it lands. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    int n = int(u_params[6] + 0.5);
    float soft = max(0.001, u_params[5]);
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float spread = u_params[4];
    float rate = max(0.25, u_params[7]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    float wind = 0.12 * sin(u_time * 0.35);
    for(int i = 0; i < 80; ++i)
    {
        if(i >= n) break;
        float fi = float(i);
        float ux = vfxHash11(fi * 17.0) * 2.0 - 1.0;
        float uz = vfxHash11(fi * 29.0) * 2.0 - 1.0;
        float phase = vfxHash11(fi * 41.0);
        float spd = 0.7 + 0.6 * vfxHash11(fi * 13.0);
        float len = 0.7 + 0.9 * vfxHash11(fi * 59.0);
        float y = fract(1.0 - u_time * rate * spd + phase);
        float shear = wind * (1.0 - y) + ux * 0.08;
        vec3 tip = clamp(vec3(
            origin.x + ux * spread + shear,
            y,
            origin.z + uz * spread + wind * 0.35 * (1.0 - y)), 0.0, 1.0);
        vec3 dir = normalize(vec3(shear * 0.4, -1.0, wind * 0.15));
        float ry = soft * (3.2 + 2.4 * len);
        vec3 d = p01 - tip;
        float along = dot(d, dir);
        if(along > soft * 0.4 || along < -ry * 2.2) continue;
        float streak = vfxStreak(d, dir, ry, soft * (1.05 + 0.35 * vfxHash11(fi * 3.0)));
        float tip_glow = vfxCoreRim(length(d), soft * 0.65);
        float life = 0.55 + 0.45 * (1.0 - y);
        float w = life * (streak + 0.9 * tip_glow);
        float splash = (1.0 - smoothstep(0.0, 0.14, y)) * life * 0.55
            * vfxSoftBand(length(vec2(p01.x - tip.x, p01.z - tip.z)), soft * 1.65);
        w += splash;
        dens += w;
        col += w * mix(vec3(0.35, 0.55, 0.95), vec3(0.85, 0.95, 1.0), tip_glow);
    }
    dens = clamp(dens * 1.85, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
