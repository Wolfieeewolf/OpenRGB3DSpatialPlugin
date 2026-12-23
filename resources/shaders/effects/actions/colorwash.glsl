// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor: a rainbow drifting through the room. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    float t = u_time * 0.25;
    float h = fract(p01.x * 0.7 + p01.z * 0.4 + t);
    vec3 c = 0.5 + 0.5 * cos(6.2831853 * (h + vec3(0.0, 0.33, 0.67)));
    float inten = u_params[1];
    out_color = vec4(c * inten, inten);
}
