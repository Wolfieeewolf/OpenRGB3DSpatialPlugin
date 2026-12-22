// SPDX-License-Identifier: GPL-2.0-or-later
/* One square per instance, always facing the camera, u_size pixels wide. */
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_color;
UNIFORMS(0) Draw
{
    mat4 u_mvp;
    vec2 u_view_size;  /* pixels */
    float u_alpha;
    float u_size;      /* line width or dot size, pixels */
};
layout(location = 0) out vec3 v_color;

void main()
{
    vec2 corner = vec2(VERTEX_ID & 1, VERTEX_ID >> 1) * 2.0 - 1.0;
    v_color = a_color;
    gl_Position = u_mvp * vec4(a_position, 1.0);
    gl_Position.xy += corner * u_size / u_view_size * gl_Position.w;
}
