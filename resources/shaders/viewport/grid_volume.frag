// SPDX-License-Identifier: GPL-2.0-or-later
/* Room grid layer: an effect's volume, its slices stacked in one picture (see grid_layer.glsl). */
vec3 sampleAtlas(int n, vec3 p01)
{
    float nf = float(max(n, 2));
    float fx = clamp(p01.x, 0.0, 1.0) * (nf - 1.0);
    float fy = clamp(p01.y, 0.0, 1.0) * (nf - 1.0);
    float fz = clamp(p01.z, 0.0, 1.0) * (nf - 1.0);
    int z0 = int(floor(fz));
    int z1 = min(z0 + 1, n - 1);
    float tz = fz - float(z0);
    float u = (fx + 0.5) / nf;
    float v0 = (float(z0) * nf + fy + 0.5) / (nf * nf);
    float v1 = (float(z1) * nf + fy + 0.5) / (nf * nf);
    vec3 c0 = textureLod(u_atlas, vec2(u, v0), 0.0).rgb;
    vec3 c1 = textureLod(u_atlas, vec2(u, v1), 0.0).rgb;
    return mix(c0, c1, tz);
}

vec3 layerColor(vec3 world, vec3 p01)
{
    vec3 samp = sampleAtlas(u_layer.atlas_n, p01);
    float shade = 1.0;
    if(u_layer.depth_shade != 0)
    {
        /* FolderVolume finish_depth: radial distance (volume-local) vs median half-extent x sqrt 3. */
        vec3 he = max(u_layer.half_ext.xyz, vec3(1e-4));
        float lo = min(he.x, min(he.y, he.z));
        float hi = max(he.x, max(he.y, he.z));
        float med = he.x + he.y + he.z - lo - hi;
        float max_r = max(med, 0.2 * hi) * 1.7320508;
        vec3 local = (p01 - 0.5) * 2.0 * he;
        float nd = min(1.0, length(local) / max(max_r, 1e-3));
        shade = 0.45 + 0.55 * (1.0 - nd * 0.6);
    }
    if(u_layer.pat_on != 0)
    {
        /* Pattern is the colour; the finish's own value is the shape mask. */
        return patternColor(world) * finishValue(samp) * shade * u_layer.brightness;
    }
    return applyFinish(samp) * shade * u_layer.brightness;
}
