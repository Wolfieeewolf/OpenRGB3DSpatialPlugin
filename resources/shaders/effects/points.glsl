// SPDX-License-Identifier: GPL-2.0-or-later
/* What every effect shader starts with. EffectGpu draws many jobs into one picture, one texel per point,
   each in its own rows, and fills in u_run, which every uniform block begins with:
   x = the job's first row, y = how many points (0: a whole picture instead). */
layout(location = 0) out vec4 frag_color;

const int kRow = 1024; /* EffectGpu::kRow */

/* Which point this texel is. */
int runPoint(ivec4 run)
{
    ivec2 cell = ivec2(gl_FragCoord.xy);
    return (cell.y - run.x) * kRow + cell.x;
}

/* Entry i of a list from EffectGpu::MakeList. */
#define LIST(list, i) texelFetch(list, ivec2((i) % kRow, (i) / kRow), 0)
