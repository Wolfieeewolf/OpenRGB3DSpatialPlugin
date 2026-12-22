// SPDX-License-Identifier: GPL-2.0-or-later
layout(location = 0) in vec2 v_uv;
UNIFORMS(0) Draw
{
    mat4 u_mvp;
    vec2 u_view_size;  /* pixels */
    float u_alpha;
    float u_size;      /* line width or dot size, pixels */
};
TEXTURE(1) sampler2D u_picture;
layout(location = 0) out vec4 frag_color;

void main()
{
    vec4 c = texture(u_picture, v_uv);
    frag_color = vec4(c.rgb, c.a * u_alpha);
}
