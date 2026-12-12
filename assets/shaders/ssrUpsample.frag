#version 410 core
// Depth-aware upsample and roughness-scaled blur for screen-space reflections: brings the raw SSR result to the
// render size with a 4-tap bilateral filter whose reach widens with roughness. Reads roughness from the half-res
// depth-roughness texture so it never needs to fetch the full-res RGBA16F surface buffer.

in vec2 TexCoords;
out vec4 FragColor;

uniform sampler2D ssrTexture;       // raw SSR (RGBA16F), depthScale times smaller than the output
uniform sampler2D viewDepthTexture; // RG16F: R view-space z, G roughness at each texel of ssrTexture
uniform sampler2D depthTexture;     // full-res prepass depth
uniform vec4 projInfo;
uniform int depthScale;
uniform float maxRoughness;

float viewZ(float depth) {
    float denom = depth * 2.0 - 1.0 + projInfo.z;
    if (abs(denom) < 1e-6)
        denom = denom < 0.0 ? -1e-6 : 1e-6;
    return -projInfo.w / denom;
}

void main() {
    ivec2 depthSize = textureSize(depthTexture, 0);
    ivec2 ssrSize = textureSize(ssrTexture, 0);
    ivec2 pixel = clamp(ivec2(gl_FragCoord.xy), ivec2(0), depthSize - 1);
    float depth = texelFetch(depthTexture, pixel, 0).r;

    vec4 outputColor = vec4(0.0);
    if (depth < 1.0 && maxRoughness > 1e-4) {
        vec2 fPos = (vec2(pixel) + 0.5) / float(max(depthScale, 1)) - 0.5;
        ivec2 base = ivec2(floor(fPos));
        ivec2 t00 = clamp(base, ivec2(0), ssrSize - 1);
        vec2 dr00 = texelFetch(viewDepthTexture, t00, 0).rg;
        float roughness = dr00.g;
        float roughFactor = clamp(roughness / max(maxRoughness, 1e-4), 0.0, 1.0);
        int stride = roughFactor > 0.35 ? 2 : 1;

        ivec2 t10 = clamp(base + ivec2(stride, 0), ivec2(0), ssrSize - 1);
        ivec2 t01 = clamp(base + ivec2(0, stride), ivec2(0), ssrSize - 1);
        ivec2 t11 = clamp(base + ivec2(stride, stride), ivec2(0), ssrSize - 1);

        vec4 s00 = texelFetch(ssrTexture, t00, 0);
        vec4 s10 = texelFetch(ssrTexture, t10, 0);
        vec4 s01 = texelFetch(ssrTexture, t01, 0);
        vec4 s11 = texelFetch(ssrTexture, t11, 0);

        if (s00.a + s10.a + s01.a + s11.a > 1e-5) {
            float z = viewZ(depth);
            float invTol = 1.0 / (0.04 * abs(z) + 0.04);
            vec2 frac = clamp(fPos - vec2(base), vec2(0.0), vec2(1.0));
            vec2 wX = mix(vec2(1.0 - frac.x, frac.x), vec2(0.5), roughFactor * 0.85);
            vec2 wY = mix(vec2(1.0 - frac.y, frac.y), vec2(0.5), roughFactor * 0.85);

            vec4 dz = (vec4(dr00.r, texelFetch(viewDepthTexture, t10, 0).r,
                            texelFetch(viewDepthTexture, t01, 0).r, texelFetch(viewDepthTexture, t11, 0).r) -
                       vec4(z)) *
                      invTol;
            vec4 depthW = 1.0 / (vec4(1.0) + dz * dz);
            vec4 spatialW = vec4(wX.x * wY.x, wX.y * wY.x, wX.x * wY.y, wX.y * wY.y);
            vec4 w = depthW * spatialW;

            vec3 colorSum = s00.rgb * (s00.a * w.x) + s10.rgb * (s10.a * w.y) + s01.rgb * (s01.a * w.z) +
                            s11.rgb * (s11.a * w.w);
            float alphaSum = s00.a * w.x + s10.a * w.y + s01.a * w.z + s11.a * w.w;
            float weightSum = w.x + w.y + w.z + w.w;

            if (weightSum > 1e-5) {
                float alpha = clamp(alphaSum / weightSum, 0.0, 1.0);
                vec3 color = alphaSum > 1e-5 ? clamp(colorSum / alphaSum, vec3(0.0), vec3(64.0)) : vec3(0.0);
                if (!any(isnan(color)) && !any(isinf(color)) && !isnan(alpha) && !isinf(alpha))
                    outputColor = vec4(color, alpha);
            }
        }
    }

    FragColor = outputColor;
}
