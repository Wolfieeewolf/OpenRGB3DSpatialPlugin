// SPDX-License-Identifier: GPL-2.0-or-later
layout(location = 0) in vec3 v_color;
UNIFORMS(0) Draw
{
    mat4 u_mvp;
    vec2 u_view_size;  /* pixels */
    float u_alpha;
    float u_size;      /* line width or dot size, pixels */
};
layout(location = 0) out vec4 frag_color;

void main()
{
    frag_color = vec4(v_color, u_alpha);
}
