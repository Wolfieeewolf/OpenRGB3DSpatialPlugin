#version 330
#extension GL_ARB_separate_shader_objects : require
// SPDX-License-Identifier: GPL-2.0-or-later
// Last shrink of a Room Ambilight picture: the colour, with how far away it is in alpha
// (blocks from the eyes x 8; 255 = 32 blocks or more, sky included).

uniform sampler2D InSampler;
uniform sampler2D DepthSampler;

layout(location = 0) in vec2 texCoord;

layout(location = 0) out vec4 fragColor;

void main() {
    // The game's depth is close to 0.05 / distance (0 = sky), so its average favours what is near.
    vec2 texel = vec2(dFdx(texCoord.x), dFdy(texCoord.y));
    float depth = 0.0;
    for(int y = 0; y < 4; y++) {
        for(int x = 0; x < 4; x++) {
            depth += textureLod(DepthSampler, texCoord + (vec2(x, y) - 1.5) * 0.25 * texel, 0.0).r;
        }
    }
    depth /= 16.0;
    // Depth is measured straight ahead; towards the picture's corners the way is longer.
    vec2 across = texCoord * 2.0 - 1.0;
    float blocks = 0.05 / max(depth, 1e-6) * sqrt(1.0 + dot(across, across));
    fragColor = vec4(texture(InSampler, texCoord).rgb, clamp(blocks * 8.0, 6.0, 255.0) / 255.0);
}
