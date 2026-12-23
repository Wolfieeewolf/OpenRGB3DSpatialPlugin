// SPDX-License-Identifier: GPL-2.0-or-later
/* Action editor: slow plasma in purple and orange. */
void volumeMain(out vec4 out_color, vec3 p01)
{
    float t = u_time;
    float n = 0.5 + 0.5 * sin(p01.x * 12.0 + t * 2.2)
                    * sin(p01.y * 10.0 - t * 1.7)
                    * sin(p01.z * 8.0 + t * 1.3);
    float pulse = mix(u_params[4], u_params[5], n);
    vec3 a = vec3(0.2, 0.05, 0.55);
    vec3 b = vec3(0.95, 0.35, 0.15);
    out_color = vec4(mix(a, b, n) * pulse * u_params[1], pulse);
}
