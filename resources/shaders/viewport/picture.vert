// SPDX-License-Identifier: GPL-2.0-or-later
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_uv;
UNIFORMS(0) Draw
{
    mat4 u_mvp;
    vec2 u_view_size;  /* pixels */
    float u_alpha;
    float u_size;      /* line width or dot size, pixels */
};
layout(location = 0) out vec2 v_uv;

void main()
{
    v_uv = a_uv;
    gl_Position = u_mvp * vec4(a_position, 1.0);
}
