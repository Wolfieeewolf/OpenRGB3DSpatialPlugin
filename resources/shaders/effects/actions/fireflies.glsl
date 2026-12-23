// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor particles: slow lights that wander and blink softly. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    int n = int(u_params[6] + 0.5);
    float soft = max(0.001, u_params[5]);
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float orbit = u_params[4];
    float t = u_time * max(0.1, u_params[7]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    for(int i = 0; i < 48; ++i)
    {
        if(i >= n) break;
        float fi = float(i);
        float a0 = vfxHash11(fi * 19.0) * 6.2831853;
        float b0 = vfxHash11(fi * 37.0) * 6.2831853;
        float c0 = vfxHash11(fi * 53.0) * 6.2831853;
        float wob = 0.55 + 0.55 * vfxHash11(fi * 71.0);
        float rad = orbit * (0.55 + 0.55 * vfxHash11(fi * 11.0));
        vec3 pos = clamp(vec3(
            origin.x + cos(a0 + t * 1.1 * wob) * rad + 0.18 * sin(c0 + t * 0.4),
            origin.y + 0.42 * sin(b0 + t * 0.85) * rad + 0.12 * cos(a0 * 0.7 + t * 0.55),
            origin.z + sin(a0 * 0.9 + t * 1.05 * wob) * rad + 0.15 * sin(b0 + t * 0.33)), 0.0, 1.0);
        float blink_t = fract(t * (0.35 + 0.55 * vfxHash11(fi * 23.0)) + a0 * 0.15);
        float blink = pow(smoothstep(0.0, 0.08, blink_t) * (1.0 - smoothstep(0.12, 0.45, blink_t)), 1.2);
        float life = 0.12 + 0.88 * blink;
        float core = vfxCoreRim(length(p01 - pos), soft);
        float w = life * (1.25 * core + 0.35 * vfxSoftBand(length(p01 - pos), soft * 1.8));
        dens += w;
        float tint = vfxHash11(fi * 3.0);
        vec3 warm = mix(vec3(1.0, 0.85, 0.25), vec3(0.55, 1.0, 0.3), tint);
        col += w * mix(warm * 0.45, warm, core);
    }
    dens = clamp(dens, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
