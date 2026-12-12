#version 330 core
// Temporal antialiasing (see taa.h): this frame's picture, drawn shifted by a part of a pixel, blended into the picture
// gathered over the frames before it, which is first moved to where each thing is now and kept to what is around it now.

in vec2 TexCoords;
out vec4 FragColor;

uniform sampler2D sceneTexture;
uniform sampler2D depthTexture;
uniform sampler2D motionTexture;    // what moved on its own (motion.frag); past 100 where nothing did
uniform sampler2D historyTexture;   // the picture so far
uniform sampler2D prevDepthTexture; // last frame's scene depth, for disocclusion checks
uniform int hasHistory;
uniform int hasPrevDepth;
uniform vec4 projInfo;
uniform vec4 beforeProjInfo;
uniform mat4 reproject; // from this frame's picture (its shift included) to the last one's
uniform vec2 shift;     // this frame's, in pixels

float linearDepth(float depth, vec4 info) {
    float denom = depth * 2.0 - 1.0 + info.z;
    if (abs(denom) < 1e-6)
        denom = denom < 0.0 ? -1e-6 : 1e-6;
    return info.w / denom; // positive distance along the view axis
}

// Colors squeezed below 1 and apart into brightness and tint: a bright speck does not outweigh what is around it
vec3 pack(vec3 c) {
    c = max(c, vec3(0.0));
    c /= 1.0 + dot(c, vec3(0.25, 0.5, 0.25));
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25)));
}

vec3 unpack(vec3 c) {
    vec3 rgb = vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
    return max(rgb, vec3(0.0)) / max(1.0 - c.x, 1e-3);
}

// The picture so far between its pixels, sharply (Catmull-Rom in 5 reads): read blurred, it would blur more each frame
vec3 historyAt(vec2 uv) {
    vec2 size = vec2(textureSize(historyTexture, 0));
    vec2 position = uv * size;
    vec2 center = floor(position - 0.5) + 0.5;
    vec2 f = position - center;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 at0 = (center - 1.0) / size, at3 = (center + 2.0) / size, at12 = (center + w2 / w12) / size;
    vec3 sum = textureLod(historyTexture, vec2(at12.x, at0.y), 0.0).rgb * (w12.x * w0.y) +
               textureLod(historyTexture, vec2(at0.x, at12.y), 0.0).rgb * (w0.x * w12.y) +
               textureLod(historyTexture, at12, 0.0).rgb * (w12.x * w12.y) +
               textureLod(historyTexture, vec2(at3.x, at12.y), 0.0).rgb * (w3.x * w12.y) +
               textureLod(historyTexture, vec2(at12.x, at3.y), 0.0).rgb * (w12.x * w3.y);
    float weights = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / weights, vec3(0.0));
}

void main() {
    ivec2 renderSize = textureSize(sceneTexture, 0);
    ivec2 outputSize = textureSize(historyTexture, 0);
    vec2 scale = vec2(renderSize) / vec2(outputSize);
    vec2 invScale = vec2(outputSize) / vec2(renderSize);
    // Output pixel center in unjittered render-texel coordinates (at 1:1 this equals ivec2(gl_FragCoord.xy))
    vec2 renderCenter = gl_FragCoord.xy * scale - 0.5;
    ivec2 base = clamp(ivec2(floor(renderCenter + 0.5)), ivec2(0), renderSize - 1);

    // What is here now, and how varied it is around (weighted by distance in output pixels so TAAU sharpens)
    vec3 sum = vec3(0.0), squares = vec3(0.0), current = vec3(0.0);
    float weights = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 samplePixel = clamp(base + ivec2(x, y), ivec2(0), renderSize - 1);
            vec3 raw = texelFetch(sceneTexture, samplePixel, 0).rgb;
            if (any(isnan(raw)) || any(isinf(raw)))
                raw = vec3(0.0);
            vec3 color = pack(raw);
            sum += color;
            squares += color * color;
            // Where this render texel actually sampled the unjittered scene, measured in output pixels
            vec2 away = ((vec2(base + ivec2(x, y)) - shift) - renderCenter) * invScale;
            float weight = exp(-2.29 * dot(away, away));
            current += color * weight;
            weights += weight;
        }
    }
    current /= max(weights, 1e-5);
    if (hasHistory == 0) {
        FragColor = vec4(unpack(current), 1.0);
        return;
    }

    // How it moved: the nearest thing around decides, so that an edge moves with what it is the edge of
    ivec2 nearest = base;
    float centerDepth = texelFetch(depthTexture, base, 0).r;
    float depth = centerDepth;
    for (int i = 0; i < 4; ++i) {
        ivec2 at = clamp(base + ivec2((i & 1) * 2 - 1, (i & 2) - 1), ivec2(0), renderSize - 1);
        float other = texelFetch(depthTexture, at, 0).r;
        if (other < depth) {
            depth = other;
            nearest = at;
        }
    }
    vec2 motion = texelFetch(motionTexture, nearest, 0).rg;
    bool cameraOnly = abs(motion.x) > 100.0;
    if (cameraOnly) { // only the camera's
        vec2 uv = (vec2(nearest) + 0.5) / vec2(renderSize);
        vec4 before = reproject * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
        motion = (uv - shift / vec2(renderSize)) - (before.xy / before.w * 0.5 + 0.5);
    }
    vec2 from = TexCoords - motion;
    if (any(lessThan(from, vec2(0.0))) || any(greaterThan(from, vec2(1.0)))) { // it was out of the picture
        FragColor = vec4(unpack(current), 1.0);
        return;
    }

    // Disocclusion check: compare this pixel's expected previous linear depth against the 2x2 range in prevDepthTexture
    bool disoccluded = false;
    if (hasPrevDepth == 1) {
        ivec2 prevSize = textureSize(prevDepthTexture, 0);
        vec2 prevPos = from * vec2(prevSize) - 0.5;
        ivec2 p0 = clamp(ivec2(floor(prevPos)), ivec2(0), prevSize - 1);
        ivec2 p1 = min(p0 + ivec2(1), prevSize - 1);
        float d00 = texelFetch(prevDepthTexture, p0, 0).r;
        float d10 = texelFetch(prevDepthTexture, ivec2(p1.x, p0.y), 0).r;
        float d01 = texelFetch(prevDepthTexture, ivec2(p0.x, p1.y), 0).r;
        float d11 = texelFetch(prevDepthTexture, p1, 0).r;
        const float kSky = 0.99999;
        if (centerDepth >= kSky) {
            float maxD = max(max(d00, d10), max(d01, d11));
            disoccluded = maxD < kSky;
        } else {
            float minD = min(min(d00, d10), min(d01, d11));
            if (minD >= kSky) {
                disoccluded = true;
            } else {
                float expectedZ;
                if (cameraOnly) {
                    vec2 centerUv = (vec2(base) + 0.5) / vec2(renderSize);
                    vec4 beforeCenter = reproject * vec4(centerUv * 2.0 - 1.0, centerDepth * 2.0 - 1.0, 1.0);
                    float expectedPrevDepth = (beforeCenter.z / beforeCenter.w) * 0.5 + 0.5;
                    expectedZ = linearDepth(expectedPrevDepth, beforeProjInfo);
                } else {
                    expectedZ = linearDepth(centerDepth, projInfo);
                }
                float z00 = d00 < kSky ? linearDepth(d00, beforeProjInfo) : 1e9;
                float z10 = d10 < kSky ? linearDepth(d10, beforeProjInfo) : 1e9;
                float z01 = d01 < kSky ? linearDepth(d01, beforeProjInfo) : 1e9;
                float z11 = d11 < kSky ? linearDepth(d11, beforeProjInfo) : 1e9;
                float zMin = min(min(z00, z10), min(z01, z11));
                float zMax = max(max(z00, z10), max(z01, z11));
                float tol = 0.02 * expectedZ + 0.05;
                disoccluded = expectedZ < zMin - tol || expectedZ > zMax + tol;
            }
        }
    }

    // The picture so far, no further from what is here than what is around here: what is no longer there goes away
    vec3 mean = sum / 9.0;
    vec3 reach = sqrt(max(squares / 9.0 - mean * mean, vec3(0.0))) * 1.25;
    vec3 history = historyAt(from);
    // What is not a number once would stay in the picture for good
    history = any(isnan(history)) || any(isinf(history)) ? unpack(current) : history;
    history = pack(history);
    vec3 off = (history - mean) / max(reach, vec3(1e-4));
    float farthest = max(abs(off.x), max(abs(off.y), abs(off.z)));
    if (farthest > 1.0)
        history = mean + (history - mean) / farthest;
    float motionPixels = length(motion * vec2(outputSize));
    float baseAlpha = mix(0.1, 0.25, clamp(motionPixels / 8.0, 0.0, 1.0));
    // When upscaling, weight by how close a render sample landed to this output pixel this frame
    float coverage = clamp(weights, 0.0, 1.0);
    float alpha = disoccluded ? 1.0 : baseAlpha * coverage;
    FragColor = vec4(unpack(mix(history, current, alpha)), 1.0);
}
