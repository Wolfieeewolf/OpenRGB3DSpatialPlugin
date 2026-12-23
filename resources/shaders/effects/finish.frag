// SPDX-License-Identifier: GPL-2.0-or-later
/* The colours of the LEDs, from what an effect's shader gave: see finish.glsl. */
layout(location = 0) out vec4 frag_color;
UNIFORMS(0) FinishBlock
{
    int u_finish; /* 0: leave it alone */
    int u_rainbow;
    int u_palette_count;
    int u_material_rich;
    float u_hue_scroll;
    float u_hue_shift;
    float u_sat_mul;
    float u_unused;
    vec4 u_palette[8];
};
TEXTURE(1) sampler2D u_raw;

#define FINISH_MODE u_finish
#define FINISH_RAINBOW u_rainbow
#define FINISH_RICH u_material_rich
#define FINISH_HUE_SCROLL u_hue_scroll
#define FINISH_HUE_SHIFT u_hue_shift
#define FINISH_SAT_MUL u_sat_mul
#define FINISH_PALETTE u_palette
#define FINISH_PALETTE_COUNT u_palette_count
#include "finish.glsl"

void main()
{
    vec4 raw = texelFetch(u_raw, ivec2(gl_FragCoord.xy), 0);
    frag_color = u_finish == 0 ? raw : vec4(clamp(applyFinish(raw.rgb), 0.0, 1.0), raw.a);
}
