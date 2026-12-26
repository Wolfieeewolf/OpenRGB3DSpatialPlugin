// SPDX-License-Identifier: GPL-2.0-or-later
/* After the author's particleMain(int i, out vec4 a, out vec4 b, out vec4 c, out vec4 d): one column per particle,
   a to d below each other, 256 side by side. Drawn once a frame, before the picture and the LEDs. */
void main()
{
    ivec2 cell = ivec2(gl_FragCoord.xy);
    vec4 p[4] = vec4[4](vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0));
    particleMain(cell.x + cell.y / 4 * 256, p[0], p[1], p[2], p[3]);
    frag_color = p[cell.y % 4];
}
