// SPDX-License-Identifier: GPL-2.0-or-later
/* Covers the whole target: the fragment shader then runs once per texel. */
void main()
{
    vec2 corner = vec2(VERTEX_ID & 1, VERTEX_ID >> 1);
    gl_Position = vec4(corner * 4.0 - 1.0, 0.0, 1.0);
}
