// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor ribbon: three curved neon tubes with beads racing along. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float reach = u_params[4];
    float radius = max(0.001, u_params[7]);
    float head = fract(u_time * max(0.15, u_params[6]) * 0.35);
    float speed = max(0.15, u_params[6]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    const int tubes = 3;
    const int segs = 20;
    for(int tube = 0; tube < tubes; ++tube)
    {
        float ft = float(tube);
        float lat = (ft - 1.0) * reach * 0.16;
        float y_bias = (ft - 1.0) * reach * 0.10;
        float head_t = fract(head + ft * 0.22);
        float r_tube = radius * (1.0 - 0.12 * abs(ft - 1.0));
        float r2 = r_tube * r_tube;
        float best_d2 = 1e9;
        float along = 0.0;
        for(int i = 0; i < segs; ++i)
        {
            float u0 = float(i) / float(segs);
            float u1 = float(i + 1) / float(segs);
            float ang0 = (u0 - 0.5) * 3.14159265;
            float ang1 = (u1 - 0.5) * 3.14159265;
            vec3 a = clamp(vec3(
                origin.x + sin(ang0) * reach + lat,
                origin.y + sin(u0 * 6.2831853 + u_time * 6.2831853 * speed) * reach * 0.22 + y_bias,
                origin.z + (u0 - 0.5) * 2.0 * reach), 0.0, 1.0);
            vec3 b = clamp(vec3(
                origin.x + sin(ang1) * reach + lat,
                origin.y + sin(u1 * 6.2831853 + u_time * 6.2831853 * speed) * reach * 0.22 + y_bias,
                origin.z + (u1 - 0.5) * 2.0 * reach), 0.0, 1.0);
            vec3 ab = b - a;
            float ab2 = dot(ab, ab);
            float t = ab2 > 1e-12 ? clamp(dot(p01 - a, ab) / ab2, 0.0, 1.0) : 0.0;
            float d2 = dot(p01 - (a + ab * t), p01 - (a + ab * t));
            if(d2 < best_d2) { best_d2 = d2; along = mix(u0, u1, t); }
        }
        float tube_d = exp(-best_d2 / r2);
        float head_dist = abs(along - head_t);
        float head_win = min(head_dist, 1.0 - head_dist);
        tube_d *= 0.38 + 0.62 * exp(-head_win * head_win * 24.0);
        tube_d += 0.20 * exp(-best_d2 / (r2 * 4.0));
        /* Accent beads racing the tube. */
        for(int k = 0; k < 3; ++k)
        {
            float fk = float(k);
            float bu = fract(head_t + 0.18 * fk + ft * 0.07);
            float ang = (bu - 0.5) * 3.14159265;
            vec3 bead = clamp(vec3(
                origin.x + sin(ang) * reach + lat,
                origin.y + sin(bu * 6.2831853 + u_time * 6.2831853 * speed) * reach * 0.22 + y_bias,
                origin.z + (bu - 0.5) * 2.0 * reach), 0.0, 1.0);
            float bd = dot(p01 - bead, p01 - bead);
            tube_d += 0.85 * exp(-bd / (r2 * 0.55));
        }
        dens += tube_d;
        float h = along * 6.2831853 + ft * 1.7;
        vec3 tc = vec3(0.55 + 0.45 * sin(h), 0.30 + 0.50 * sin(h + 2.094), 0.70 + 0.30 * sin(h + 4.188));
        tc = mix(tc, vec3(1.0), exp(-head_win * head_win * 36.0) * 0.55);
        col += tube_d * tc;
    }
    dens = clamp(dens * 1.15, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
