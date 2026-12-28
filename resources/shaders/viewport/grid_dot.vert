// SPDX-License-Identifier: GPL-2.0-or-later
/* Room grid: one square per grid point. Where the points are and the colours layers/layer.glsl or
   grid_light.frag worked out for them come from two textures of the same size. */
UNIFORMS(0) Draw
{
    mat4 u_mvp;
    vec2 u_view_size;  /* pixels */
    float u_alpha;
    float u_size;      /* line width or dot size, pixels */
};
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_colors;
layout(location = 0) out vec3 v_color;
layout(location = 1) out vec2 v_corner;

void main()
{
    int columns = textureSize(u_points, 0).x;
    ivec2 cell = ivec2(INSTANCE_ID % columns, INSTANCE_ID / columns);
    v_corner = vec2(VERTEX_ID & 1, VERTEX_ID >> 1) * 2.0 - 1.0;
    vec4 color = texelFetch(u_colors, cell, 0);
    v_color = color.rgb;
    gl_Position = u_mvp * vec4(texelFetch(u_points, cell, 0).xyz, 1.0);
    /* On whole pixels: a small dot between them is spread thin over its neighbours and looks dim. */
    vec2 size = max(round(vec2(u_size)), 1.0);
    vec2 low = round((gl_Position.xy / gl_Position.w * 0.5 + 0.5) * u_view_size - 0.5 * size);
    vec2 pixel = low + (v_corner * 0.5 + 0.5) * size;
    if(gl_Position.w > 0.0) gl_Position.xy = (pixel / u_view_size * 2.0 - 1.0) * gl_Position.w;
    if(color.a < 0.5) gl_Position = vec4(2.0, 2.0, 2.0, 1.0); /* unlit: must not hide the lit ones */
}
