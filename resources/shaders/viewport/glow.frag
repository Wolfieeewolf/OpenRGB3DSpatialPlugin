// SPDX-License-Identifier: GPL-2.0-or-later
/* A round, soft dot of light. */
layout(location = 0) in vec3 v_color;
layout(location = 1) in vec2 v_corner;
layout(location = 0) out vec4 frag_color;

void main()
{
    float r = dot(v_corner, v_corner);
    if(r > 1.0)
    {
        discard;
    }
    frag_color = vec4(v_color * pow(1.0 - r, 1.5), 1.0);
}
