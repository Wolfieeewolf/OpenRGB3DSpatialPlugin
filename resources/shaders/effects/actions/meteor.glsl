// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor particles: bright heads falling across the room with long tails. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    int n = int(u_params[6] + 0.5);
    float soft = max(0.001, u_params[5]);
    float reach = u_params[4];
    float rate = max(0.15, u_params[7]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    for(int i = 0; i < 48; ++i)
    {
        if(i >= n) break;
        float fi = float(i);
        float sx = vfxHash11(fi * 11.0);
        float sz = vfxHash11(fi * 23.0);
        float phase = vfxHash11(fi * 47.0);
        float spd = 0.65 + 0.7 * vfxHash11(fi * 31.0);
        float age = fract(u_time * rate * spd + phase);
        vec3 dir = normalize(vec3(
            0.25 + 0.7 * sx,
            -0.75 - 0.2 * vfxHash11(fi * 5.0),
            0.15 + 0.6 * sz));
        vec3 start = vec3(0.05 + sx * 0.55, 0.92 + 0.06 * vfxHash11(fi * 9.0), 0.08 + sz * 0.55);
        vec3 head = clamp(start + dir * (age * (0.9 + 0.5 * reach)), 0.0, 1.0);
        float life = pow(1.0 - age, 1.25) * smoothstep(0.0, 0.08, age);
        vec3 d = p01 - head;
        float head_w = life * 1.55 * vfxCoreRim(length(d), soft * 0.7);
        float tail_w = life * vfxStreak(d, dir, soft * (2.6 + 2.0 * (1.0 - age)), soft * 0.75);
        float beads = 0.0;
        for(int k = 1; k <= 3; ++k)
        {
            float fk = float(k);
            vec3 bp = clamp(head - dir * (0.05 * fk * reach), 0.0, 1.0);
            beads += life * (0.55 / fk) * vfxCoreRim(length(p01 - bp), soft * 0.95);
        }
        float w = head_w + tail_w + beads;
        dens += w;
        col += w * vfxPalette3(life, vec3(0.7, 0.12, 0.02), vec3(1.0, 0.5, 0.12), vec3(1.0, 0.97, 0.9));
    }
    dens = clamp(dens * 1.45, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
