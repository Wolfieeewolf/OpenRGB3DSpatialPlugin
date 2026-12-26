// SPDX-License-Identifier: GPL-2.0-or-later
/* After stripMain(out vec4 out_color, in float s01): u_width even steps along the strip. */
void main()
{
    int i = runPoint(u_run);
    vec4 c = vec4(0.0);
    stripMain(c, clamp((float(i) + 0.5) / u_width, 0.0, 1.0));
    bool lit = u_run.y == 0 || i < u_run.y;
    frag_color = lit ? vec4(clamp(c.rgb, 0.0, 1.0), 1.0) : vec4(0.0);
}
