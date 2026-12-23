// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor ribbon: a light plane goes through the room once, with a faint one on each side. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    vec3 origin = vec3(u_params[1], u_params[2], u_params[3]);
    float reach = u_params[4];
    float head = clamp(u_params[5], 0.0, 1.0);
    float radius = max(0.001, u_params[7]);
    float prog = clamp(u_params[0], 0.0, 1.0);
    float plane = mix(origin.x - reach, origin.x + reach, head);
    float dens = 0.0;
    vec3 col = vec3(0.0);
    for(int g = 0; g < 3; ++g)
    {
        float fg = float(g);
        float offset = (fg - 1.0) * radius * 2.8;
        float dx = p01.x - (plane + offset);
        float dz = p01.z - (origin.z + (p01.x - origin.x) * 0.08);
        float d = sqrt(dx * dx + dz * dz * 0.35);
        float w = vfxCoreRim(d, radius);
        w *= 0.85 + 0.15 * (1.0 - abs(p01.y - origin.y));
        w *= 0.45 + 0.55 * exp(-abs(dx) * 10.0);
        float amp = (g == 1) ? 1.0 : 0.35;
        w *= amp;
        dens += w;
        vec3 cool = vec3(0.0, 0.35, 0.55);
        vec3 hot = vec3(0.55, 1.0, 1.0);
        col += w * mix(cool, hot, clamp(w * 1.4, 0.0, 1.0));
    }
    dens *= vfxEnvOnce(prog);
    dens = clamp(dens * 1.40, 0.0, 1.0);
    if(dens < 1e-4) { out_color = vec4(0.0); return; }
    out_color = vec4(clamp(col / max(dens, 1e-4), 0.0, 1.0) * dens, dens);
}
