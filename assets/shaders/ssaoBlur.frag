#version 410 core
// Blurs the AO at its own size: 16 taps around the pixel (the noise pattern's 4x4 period, so the pattern averages out),
// each weighted by how close its depth is to the pixel's, so occlusion does not bleed across edges. The lit shader
// brings it to the render size (ambientOcclusion in fragmentShader.frag).

in vec2 TexCoords;
out vec2 Occlusion; // as ssao.frag's

uniform sampler2D aoTexture; // the raw AO and its depth

const vec4 kGatheredX = vec4(0.0, 1.0, 1.0, 0.0), kGatheredY = vec4(1.0, 1.0, 0.0, 0.0); // textureGather's order

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(aoTexture, pixel, 0).g;
    float tolerance = 0.03 * depth + 0.03;
    vec2 texel = 1.0 / vec2(textureSize(aoTexture, 0));

    float sum = 0.0, weights = 0.0;
    for (int n = 0; n < 4; ++n) { // four taps to a read; past the screen's edge the last pixels repeat
        vec2 corner = vec2(ivec2(n & 1, n >> 1) * 2 - 1);
        vec2 at = (vec2(pixel) + corner + 1.0) * texel;
        vec4 occlusion = textureGather(aoTexture, at, 0), tapDepth = textureGather(aoTexture, at, 1);
        vec4 spatial = (1.0 - 0.2 * abs(corner.x + kGatheredX)) * (1.0 - 0.2 * abs(corner.y + kGatheredY));
        vec4 difference = (tapDepth - depth) / tolerance;
        vec4 weight = spatial * exp(-difference * difference) + 1e-4;
        sum += dot(occlusion, weight);
        weights += dot(weight, vec4(1.0));
    }
    Occlusion = vec2(sum / weights, depth);
}
