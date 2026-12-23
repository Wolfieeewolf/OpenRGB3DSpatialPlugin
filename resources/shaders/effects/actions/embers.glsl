// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor particles: glowing bits rising from the floor. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    int n = int(u_params[6] + 0.5);
    float soft = max(0.001, u_params[5]);
    float spread = u_params[4];
    float rate = max(0.08, u_params[7]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    for(int i = 0; i < 64; ++i)
    {
        if(i >= n) break;
        float fi = float(i);
        float ux = vfxHash11(fi * 17.0);
        float uz = vfxHash11(fi * 29.0);
        float phase = vfxHash11(fi * 41.0);
        float spd = 0.45 + 0.7 * vfxHash11(fi * 13.0);
        float rise = fract(u_time * rate * spd + phase);
        float wob = 0.08 * sin(u_time * (0.7 + vfxHash11(fi * 7.0)) + fi);
        vec3 pos = clamp(vec3(
            0.12 + ux * 0.76 + wob + (ux - 0.5) * spread * 0.15,
            rise,
            0.12 + uz * 0.76 + 0.6 * wob), 0.0, 1.0);
        float life = 0.35 + 0.65 * sin(3.14159265 * rise);
        float pop = pow(vfxHash11(fi * 3.0 + floor(u_time * 0.5)), 8.0);
        life += pop * 0.9;
        float core = vfxCoreRim(length(p01 - pos), soft);
        float w = life * (1.15 * core + 0.4 * vfxSoftBand(length(p01 - pos), soft * 1.9));
        dens += w;
        col += w * mix(vfxHeatRgb(0.25 + 0.55 * core), vec3(1.0, 0.9, 0.55), pop);
    }
    dens = clamp(dens * 1.15, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
