// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor particles: sparks fly out from the centre once, streaks first, then slow glow. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    int n = int(u_params[6] + 0.5);
    float soft = max(0.001, u_params[5]);
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float reach = u_params[4];
    float prog = clamp(u_params[0], 0.0, 1.0);
    float speed = max(0.15, u_params[7]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    float gate = vfxEnvOnce(prog) * pow(max(0.0, 1.0 - prog * 0.35), 0.85);
    if(gate < 1e-4) { out_color = vec4(0.0); return; }
    for(int i = 0; i < 64; ++i)
    {
        if(i >= n) break;
        float fi = float(i);
        float u = vfxHash11(fi * 17.1 + 3.1);
        float v = vfxHash11(fi * 29.7 + 7.3);
        float z = u * 2.0 - 1.0;
        float a = v * 6.2831853;
        float rr = sqrt(max(0.0, 1.0 - z * z));
        vec3 dir = normalize(vec3(rr * cos(a), rr * sin(a) * 0.85 + 0.25, z));
        float phase = vfxHash11(fi * 13.0 + 1.7) * 0.18;
        float life_scale = 0.75 + 0.45 * vfxHash11(fi * 7.3);
        float age = clamp((prog * speed * 1.15 + phase) * life_scale, 0.0, 1.0);
        if(age >= 0.995) continue;
        float dist = age * reach * (0.85 + 0.3 * vfxHash11(fi * 5.1));
        vec3 pos = origin + dir * dist;
        pos.y -= age * age * 0.22 * reach;
        pos = clamp(pos, 0.0, 1.0);
        float life = age < 0.18 ? (age / 0.18) : pow(1.0 - (age - 0.18) / 0.82, 1.7);
        life *= gate;
        vec3 d = p01 - pos;
        float streak = vfxStreak(d, dir, soft * (2.4 + 1.6 * (1.0 - age)), soft * 0.85);
        float core = vfxCoreRim(length(d), soft * 0.55);
        float w = life * (streak + core * 1.15);
        dens += w;
        vec3 mid = vec3(1.0, 0.45 + 0.2 * vfxHash11(fi + 2.0), 0.08);
        col += w * vfxPalette3(life, vec3(0.55, 0.12, 0.02), mid, vec3(1.0, 0.95, 0.85));
    }
    dens = clamp(dens * 1.30, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
