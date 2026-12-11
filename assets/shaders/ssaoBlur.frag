#version 410 core
// Blurs the AO and brings it to the render size in one pass: 16 taps around the pixel (the noise pattern's 4x4 period,
// so the pattern averages out), each weighted by how close its depth is to the pixel's, so occlusion does not bleed
// across edges.

in vec2 TexCoords;
out float FragColor;

uniform sampler2D aoTexture;    // the raw AO, depthScale times smaller than the output
uniform sampler2D viewDepthTexture; // the view-space z of each texel of aoTexture
uniform sampler2D depthTexture; // the depth prepass, at the output's size
uniform vec4 projInfo;          // see ssao.frag
uniform int depthScale;

const ivec2 kGathered[4] = ivec2[](ivec2(0, 1), ivec2(1, 1), ivec2(1, 0), ivec2(0, 0)); // textureGather's order

float viewZ(float depth) { return -projInfo.w / (depth * 2.0 - 1.0 + projInfo.z); }

void main() {
    ivec2 depthSize = textureSize(depthTexture, 0);
    ivec2 aoSize = textureSize(aoTexture, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(depthTexture, pixel, 0).r;
    if (depth >= 1.0) {
        FragColor = 1.0;
        return;
    }
    float z = viewZ(depth);
    float tolerance = 0.03 * abs(z) + 0.03;

    ivec2 base = pixel / depthScale;
    float sum = 0.0, weights = 0.0;
    for (int n = 0; n < 4; ++n) { // four taps to a read
        ivec2 corner = base + ivec2(n & 1, n >> 1) * 2 - 1;
        vec2 at = vec2(corner + 1) / vec2(aoSize);
        vec4 occlusion = textureGather(aoTexture, at), tapZ = textureGather(viewDepthTexture, at);
        for (int k = 0; k < 4; ++k) {
            ivec2 tap = corner + kGathered[k];
            if (tap.x < 0 || tap.y < 0 || tap.x >= aoSize.x || tap.y >= aoSize.y)
                continue;
            ivec2 tapPixel = min(tap * depthScale, depthSize - 1);
            vec2 distance = abs(vec2(pixel - tapPixel)) / float(depthScale);
            float spatial = (1.0 - 0.2 * distance.x) * (1.0 - 0.2 * distance.y);
            float depthDifference = (tapZ[k] - z) / tolerance;
            float weight = spatial * exp(-depthDifference * depthDifference) + 1e-4;
            sum += occlusion[k] * weight;
            weights += weight;
        }
    }
    FragColor = sum / weights;
}
