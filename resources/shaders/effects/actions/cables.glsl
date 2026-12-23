// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor ribbon: a loose bundle of glowing cables. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float reach = u_params[4];
    float radius = max(0.001, u_params[7]);
    float speed = max(0.15, u_params[6]);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    const int cables = 5;
    const int segs = 18;
    for(int c = 0; c < cables; ++c)
    {
        float fc = float(c);
        float yaw = fc * 1.256637;
        float lift = (fc - 2.0) * reach * 0.09;
        float head = fract(u_time * speed * 0.28 + fc * 0.17);
        float r_c = radius * (0.75 + 0.08 * sin(fc * 2.1));
        float r2 = r_c * r_c;
        float best_d2 = 1e9;
        float along = 0.0;
        for(int i = 0; i < segs; ++i)
        {
            float u0 = float(i) / float(segs);
            float u1 = float(i + 1) / float(segs);
            float w0 = sin(u0 * 6.2831853 * 1.5 + u_time * speed + yaw) * reach * 0.18;
            float w1 = sin(u1 * 6.2831853 * 1.5 + u_time * speed + yaw) * reach * 0.18;
            vec3 a = clamp(vec3(
                origin.x + (u0 - 0.5) * 2.0 * reach * cos(yaw) + w0 * sin(yaw),
                origin.y + lift + sin(u0 * 3.14159265) * reach * 0.35,
                origin.z + (u0 - 0.5) * 2.0 * reach * sin(yaw) - w0 * cos(yaw)), 0.0, 1.0);
            vec3 b = clamp(vec3(
                origin.x + (u1 - 0.5) * 2.0 * reach * cos(yaw) + w1 * sin(yaw),
                origin.y + lift + sin(u1 * 3.14159265) * reach * 0.35,
                origin.z + (u1 - 0.5) * 2.0 * reach * sin(yaw) - w1 * cos(yaw)), 0.0, 1.0);
            vec3 ab = b - a;
            float ab2 = dot(ab, ab);
            float t = ab2 > 1e-12 ? clamp(dot(p01 - a, ab) / ab2, 0.0, 1.0) : 0.0;
            float d2 = dot(p01 - (a + ab * t), p01 - (a + ab * t));
            if(d2 < best_d2) { best_d2 = d2; along = mix(u0, u1, t); }
        }
        float tube_d = exp(-best_d2 / r2);
        float head_dist = abs(along - head);
        float head_win = min(head_dist, 1.0 - head_dist);
        tube_d *= 0.40 + 0.60 * exp(-head_win * head_win * 20.0);
        tube_d += 0.18 * exp(-best_d2 / (r2 * 3.8));
        float bu = fract(head);
        float bw = sin(bu * 6.2831853 * 1.5 + u_time * speed + yaw) * reach * 0.18;
        vec3 bead = clamp(vec3(
            origin.x + (bu - 0.5) * 2.0 * reach * cos(yaw) + bw * sin(yaw),
            origin.y + lift + sin(bu * 3.14159265) * reach * 0.35,
            origin.z + (bu - 0.5) * 2.0 * reach * sin(yaw) - bw * cos(yaw)), 0.0, 1.0);
        tube_d += 0.95 * exp(-dot(p01 - bead, p01 - bead) / (r2 * 0.45));
        dens += tube_d;
        vec3 cool = vec3(0.15, 0.75, 1.0);
        vec3 hot = vec3(1.0, 0.25, 0.85);
        vec3 tc = mix(cool, hot, fract(fc * 0.19 + along));
        tc = mix(tc, vec3(1.0), exp(-head_win * head_win * 32.0) * 0.5);
        col += tube_d * tc;
    }
    dens = clamp(dens * 1.10, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
