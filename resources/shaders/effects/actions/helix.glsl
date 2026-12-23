// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor ribbon: a turning double helix. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float reach = u_params[4];
    float height = u_params[6];
    float radius = max(0.001, u_params[7]);
    float spin = u_time * 2.15;
    float head = fract(u_time * 0.32);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    const int strands = 2;
    const int segs = 32;
    for(int strand = 0; strand < strands; ++strand)
    {
        float fs = float(strand);
        float phase = fs * 3.14159265;
        float head_t = fract(head + fs * 0.5);
        float r2 = radius * radius;
        float best_d2 = 1e9;
        float along = 0.0;
        for(int i = 0; i < segs; ++i)
        {
            float u0 = float(i) / float(segs);
            float u1 = float(i + 1) / float(segs);
            float ang0 = u0 * 6.2831853 * 2.35 + spin + phase;
            float ang1 = u1 * 6.2831853 * 2.35 + spin + phase;
            float r0 = reach * (0.92 + 0.08 * sin(u0 * 12.0 + spin));
            float r1 = reach * (0.92 + 0.08 * sin(u1 * 12.0 + spin));
            vec3 a = clamp(vec3(origin.x + cos(ang0) * r0,
                                origin.y + (u0 - 0.5) * 2.0 * height,
                                origin.z + sin(ang0) * r0), 0.0, 1.0);
            vec3 b = clamp(vec3(origin.x + cos(ang1) * r1,
                                origin.y + (u1 - 0.5) * 2.0 * height,
                                origin.z + sin(ang1) * r1), 0.0, 1.0);
            vec3 ab = b - a;
            float ab2 = dot(ab, ab);
            float t = ab2 > 1e-12 ? clamp(dot(p01 - a, ab) / ab2, 0.0, 1.0) : 0.0;
            float d2 = dot(p01 - (a + ab * t), p01 - (a + ab * t));
            if(d2 < best_d2) { best_d2 = d2; along = mix(u0, u1, t); }
        }
        float tube_d = exp(-best_d2 / r2);
        float head_dist = abs(along - head_t);
        float head_win = min(head_dist, 1.0 - head_dist);
        tube_d *= 0.35 + 0.65 * exp(-head_win * head_win * 22.0);
        tube_d += 0.22 * exp(-best_d2 / (r2 * 4.5));
        for(int k = 0; k < 4; ++k)
        {
            float fk = float(k);
            float bu = fract(head_t + 0.14 * fk);
            float ang = bu * 6.2831853 * 2.35 + spin + phase;
            float rr = reach * (0.92 + 0.08 * sin(bu * 12.0 + spin));
            vec3 bead = clamp(vec3(origin.x + cos(ang) * rr,
                                   origin.y + (bu - 0.5) * 2.0 * height,
                                   origin.z + sin(ang) * rr), 0.0, 1.0);
            float bd = dot(p01 - bead, p01 - bead);
            tube_d += 0.75 * exp(-bd / (r2 * 0.50));
        }
        dens += tube_d;
        float h = along * 6.2831853 + spin * 0.5 + phase;
        vec3 tc = vec3(0.45 + 0.55 * sin(h), 0.30 + 0.50 * sin(h + 2.094), 0.70 + 0.30 * sin(h + 4.188));
        tc = mix(tc, vec3(1.0), exp(-head_win * head_win * 40.0) * 0.55);
        col += tube_d * tc;
    }
    dens = clamp(dens * 1.15, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
