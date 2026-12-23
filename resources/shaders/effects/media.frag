// SPDX-License-Identifier: GPL-2.0-or-later
/* Action media clips: the picture's texel at each LED, or the brightest of its whole column. */
UNIFORMS(0) Media
{
    ivec4 u_run;
    ivec4 u_size; /* xy: the picture */
};
TEXTURE(1) sampler2D u_uvs;    /* xy: where, z: 1 for the column */
TEXTURE(2) sampler2D u_media;
TEXTURE(3) sampler2D u_column;

void main()
{
    int i = runPoint(u_run);
    vec4 at = LIST(u_uvs, clamp(i, 0, u_run.y - 1));
    vec2 uv = clamp(at.xy, 0.0, 1.0);
    /* As UvToX / UvToY on the CPU: rounded, with v upside down. */
    ivec2 last = u_size.xy - 1;
    ivec2 texel = clamp(ivec2(floor(vec2(uv.x, 1.0 - uv.y) * vec2(last) + 0.5)), ivec2(0), last);
    vec4 c = at.z > 0.5 ? texelFetch(u_column, ivec2(texel.x, 0), 0) : texelFetch(u_media, texel, 0);
    bool lit = i < u_run.y && c.a >= 16.0 / 255.0;
    frag_color = lit ? vec4(c.rgb, 1.0) : vec4(0.0);
}
