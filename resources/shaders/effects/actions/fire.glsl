// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor: flames from the floor. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    float t = u_time;
    float y = p01.y;
    float n = sin((p01.x + p01.z) * 18.0 + t * 6.0) * 0.5 + 0.5;
    n *= sin(p01.x * 31.0 - t * 4.0) * 0.5 + 0.5;
    float flame = pow(clamp(1.0 - y + n * 0.35, 0.0, 1.0), 1.6);
    flame *= smoothstep(0.0, 0.2, y + 0.05);
    vec3 cool = vec3(0.05, 0.0, 0.0);
    vec3 hot = vec3(1.0, 0.55, 0.08);
    vec3 tip = vec3(1.0, 0.95, 0.55);
    vec3 col = mix(cool, hot, clamp(flame * 1.4, 0.0, 1.0));
    col = mix(col, tip, pow(flame, 3.0));
    float inten = flame * u_params[1];
    out_color = vec4(col * inten, inten);
}
