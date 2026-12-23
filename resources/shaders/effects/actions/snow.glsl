// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor: falling snow. */
float hash13(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 33.33);
    return fract((p.x + p.y) * p.z);
}
void volumeMain(out vec4 out_color, vec3 p01)
{
    float t = u_time * 0.35;
    float dens = 0.0;
    for(int i = 0; i < 12; ++i)
    {
        float fi = float(i);
        vec3 cell = floor(p01 * (4.0 + fi * 0.35));
        float h = hash13(cell + fi);
        vec3 center = (cell + 0.5) / (4.0 + fi * 0.35);
        center.y = fract(center.y - t * (0.4 + h * 0.8) - h);
        float d = length(p01 - center);
        dens += smoothstep(0.06, 0.0, d) * (0.35 + 0.65 * h);
    }
    dens = clamp(dens, 0.0, 1.0) * u_params[1];
    out_color = vec4(vec3(0.85, 0.92, 1.0) * dens, dens);
}
