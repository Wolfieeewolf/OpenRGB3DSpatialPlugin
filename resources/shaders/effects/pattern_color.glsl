// SPDX-License-Identifier: GPL-2.0-or-later
/* A kernel as another effect's colours (SpatialEffect3D::PreparePattern): how strong, and which colour. */
void volumeMain(out vec4 out_color, in vec3 p01)
{
    float tone;
    float value = kernelAt(p01, int(u_params[0] + 0.5), u_params[1], u_params[2], u_time, tone);
    out_color = vec4(value, tone, 0.0, 1.0);
}
