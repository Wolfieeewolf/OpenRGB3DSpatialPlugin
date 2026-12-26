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
    v_color = texelFetch(u_colors, cell, 0).rgb;
    gl_Position = u_mvp * vec4(texelFetch(u_points, cell, 0).xyz, 1.0);
    gl_Position.xy += v_corner * u_size / u_view_size * gl_Position.w;
}
