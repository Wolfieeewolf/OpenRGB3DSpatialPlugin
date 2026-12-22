// SPDX-License-Identifier: GPL-2.0-or-later
/* One line per instance, drawn as a thin quad: wide lines don't exist on Direct3D and Metal, and
   most OpenGL core drivers draw every line one pixel wide. */
layout(location = 0) in vec3 a_from;
layout(location = 1) in vec3 a_from_color;
layout(location = 2) in vec3 a_to;
layout(location = 3) in vec3 a_to_color;
UNIFORMS(0) Draw
{
    mat4 u_mvp;
    vec2 u_view_size;  /* pixels */
    float u_alpha;
    float u_size;      /* line width or dot size, pixels */
};
layout(location = 0) out vec3 v_color;

const float MIN_W = 0.01; /* just in front of the camera (the near plane is further out) */

void main()
{
    vec4 from = u_mvp * vec4(a_from, 1.0);
    vec4 to = u_mvp * vec4(a_to, 1.0);
    vec3 from_color = a_from_color;
    vec3 to_color = a_to_color;
    if(from.w < MIN_W && to.w < MIN_W)
    {
        v_color = vec3(0.0);
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0); /* behind the camera: nothing to draw */
        return;
    }
    /* Cut off the part behind the camera, or the end would be mirrored across the view. */
    if(from.w < MIN_W)
    {
        float t = (MIN_W - from.w) / (to.w - from.w);
        from = mix(from, to, t);
        from_color = mix(from_color, to_color, t);
    }
    else if(to.w < MIN_W)
    {
        float t = (MIN_W - to.w) / (from.w - to.w);
        to = mix(to, from, t);
        to_color = mix(to_color, from_color, t);
    }

    vec2 along = (to.xy / to.w - from.xy / from.w) * u_view_size;
    float len = length(along);
    vec2 dir = len > 1e-6 ? along / len : vec2(1.0, 0.0);
    float side = (VERTEX_ID & 1) == 0 ? -1.0 : 1.0;
    bool at_end = VERTEX_ID >= 2;
    vec4 pos = at_end ? to : from;
    pos.xy += vec2(-dir.y, dir.x) * side * u_size / u_view_size * pos.w;
    v_color = at_end ? to_color : from_color;
    gl_Position = pos;
}
