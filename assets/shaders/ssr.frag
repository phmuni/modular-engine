#version 410 core
// Screen-space reflections: marches each glossy pixel's reflection ray through the prepass depth buffer in screen
// space using exact perspective-correct linear depth interpolation with 5 binary refinement steps, then reprojects
// the hit into the previous frame's resolved HDR scene color. Outputs reflected radiance in rgb and confidence in a,
// plus (view-space depth, roughness) in attachment 1 for the depth-aware upsample.

in vec2 TexCoords;
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec2 ViewDepthRoughness;

uniform sampler2D depthTexture;     // full-res prepass depth
uniform sampler2D surfaceTexture;   // full-res prepass surface: RG oct view normal, B roughness, A 1 for lit opaque
uniform sampler2D prevColorTexture; // previous frame's resolved HDR scene color (or TAA's gathered picture)
uniform mat4 projection;
uniform vec4 projInfo;              // 1 / P[0][0], 1 / P[1][1], P[2][2], P[3][2]
uniform vec2 projShift;             // P[2][0], P[2][1] (TAA subpixel shift, 0 when off)
uniform mat4 viewToPrevClip;        // prevUnjitteredVP * inverse(currentView)
uniform int hasHistory;
uniform int depthScale;             // 2 for half resolution, 1 for full
uniform int maxSteps;               // 16, 32 or 64
uniform float maxDistance;
uniform float thickness;
uniform float maxRoughness;
uniform float intensity;
uniform float nearPlane;
uniform int frame;

float viewZ(float depth) {
    float denom = depth * 2.0 - 1.0 + projInfo.z;
    if (abs(denom) < 1e-6)
        denom = denom < 0.0 ? -1e-6 : 1e-6;
    return -projInfo.w / denom;
}

vec3 viewPosFromDepth(vec2 uv, float depth) {
    float z = viewZ(depth);
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3((ndc + projShift) * projInfo.xy * -z, z);
}

vec2 octSignNotZero(vec2 v) {
    return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

vec3 decodeOctNormal(vec2 p) {
    vec3 n = vec3(p.x, p.y, 1.0 - abs(p.x) - abs(p.y));
    if (n.z < 0.0)
        n.xy = (1.0 - abs(n.yx)) * octSignNotZero(n.xy);
    float len = length(n);
    return len > 1e-6 ? (n / len) : vec3(0.0, 0.0, 1.0);
}

// Interleaved gradient noise (Jimenez 2014), turned each frame when TAA is active
float interleavedGradientNoise(vec2 pixel, int frameIndex) {
    pixel += float(frameIndex & 63) * vec2(5.588238, 5.588238);
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

void main() {
    ivec2 depthSize = textureSize(depthTexture, 0);
    ivec2 pixel = clamp(ivec2(gl_FragCoord.xy) * depthScale, ivec2(0), depthSize - 1);
    float depth = texelFetch(depthTexture, pixel, 0).r;
    float z = viewZ(depth);
    vec4 surface = texelFetch(surfaceTexture, pixel, 0);
    float roughness = surface.b;
    float validSurface = surface.a;
    ViewDepthRoughness = vec2(z, roughness);

    vec4 result = vec4(0.0);
    if (hasHistory == 1 && depth < 1.0 && validSurface > 0.5 && roughness < maxRoughness && maxRoughness > 1e-4 &&
        intensity > 0.0) {
        vec2 startUv = (vec2(pixel) + 0.5) / vec2(depthSize);
        vec3 origin = viewPosFromDepth(startUv, depth);
        vec3 N = decodeOctNormal(surface.rg);
        vec3 V = normalize(origin);
        vec3 R = normalize(reflect(V, N));

        float backFade = clamp(1.0 - max(R.z, 0.0) * 2.0, 0.0, 1.0);
        if (backFade > 0.0) {
            // Offset slightly along the surface normal to avoid self-intersection on the first step
            vec3 startView = origin + N * (0.02 + 0.002 * abs(origin.z));
            float rayLength = maxDistance;
            if (startView.z + R.z * rayLength > -nearPlane && R.z > 1e-5)
                rayLength = min(rayLength, max((-nearPlane - startView.z) / R.z, 0.0));

            if (rayLength > 1e-3) {
                vec3 endView = startView + R * rayLength;
                vec4 startClip = projection * vec4(startView, 1.0);
                vec4 endClip = projection * vec4(endView, 1.0);
                float k0 = 1.0 / max(startClip.w, 1e-5);
                float k1 = 1.0 / max(endClip.w, 1e-5);
                vec3 p0 = startClip.xyz * k0 * 0.5 + 0.5;
                vec3 p1 = endClip.xyz * k1 * 0.5 + 0.5;

                // Clip the 2D screen ray to [0, 1] x [0, 1] so steps are not wasted outside the viewport
                vec3 dp = p1 - p0;
                float tScreenMax = 1.0;
                if (abs(dp.x) > 1e-6)
                    tScreenMax = min(tScreenMax, ((dp.x > 0.0 ? 1.0 : 0.0) - p0.x) / dp.x);
                if (abs(dp.y) > 1e-6)
                    tScreenMax = min(tScreenMax, ((dp.y > 0.0 ? 1.0 : 0.0) - p0.y) / dp.y);
                tScreenMax = clamp(tScreenMax, 0.0, 1.0);

                if (tScreenMax > 1e-5) {
                    float jitter = interleavedGradientNoise(gl_FragCoord.xy, frame);
                    float dt = tScreenMax / float(max(maxSteps, 1));
                    float t = dt * (0.25 + 0.75 * jitter);
                    vec3 pStep = dp * dt;
                    vec3 p = p0 + dp * t;
                    float prevT = 0.0;
                    bool hit = false;
                    bool wasBehind = false;
                    float hitT = 0.0;

                    // Hyperbolic depth p.z is affine in 1/w and therefore exactly linear along screen-space t:
                    // no divisions are needed during the coarse march or binary refinement.
                    for (int i = 0; i < maxSteps; ++i) {
                        if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0)
                            break;
                        float sampledDepth = textureLod(depthTexture, p.xy, 0.0).r;
                        bool isBehind = sampledDepth < 1.0 && p.z > sampledDepth;
                        if (isBehind && !wasBehind) {
                            float lo = prevT;
                            float hi = t;
                            for (int b = 0; b < 5; ++b) {
                                float mid = 0.5 * (lo + hi);
                                vec3 mp = p0 + dp * mid;
                                float mDepth = textureLod(depthTexture, mp.xy, 0.0).r;
                                if (mDepth < 1.0 && mp.z > mDepth)
                                    hi = mid;
                                else
                                    lo = mid;
                            }
                            vec3 fp = p0 + dp * hi;
                            float fDepth = textureLod(depthTexture, fp.xy, 0.0).r;
                            float fDiff = viewZ(fDepth) - viewZ(fp.z);
                            if (fDepth < 1.0 && fDiff >= -0.02 && fDiff < thickness) {
                                hit = true;
                                hitT = hi;
                                break;
                            }
                        }
                        wasBehind = isBehind;
                        prevT = t;
                        t += dt;
                        p += pStep;
                    }

                    if (hit) {
                        vec3 Q0 = startView * k0;
                        vec3 Q1 = endView * k1;
                        float hitK = max(mix(k0, k1, hitT), 1e-6);
                        vec3 hitView = mix(Q0, Q1, hitT) / hitK;
                        vec4 prevClip = viewToPrevClip * vec4(hitView, 1.0);
                        if (prevClip.w > 1e-5) {
                            vec2 prevUv = (prevClip.xy / prevClip.w) * 0.5 + 0.5;
                            if (prevUv.x >= 0.0 && prevUv.x <= 1.0 && prevUv.y >= 0.0 && prevUv.y <= 1.0) {
                                vec3 color = textureLod(prevColorTexture, prevUv, 0.0).rgb;
                                color = clamp(color, vec3(0.0), vec3(64.0));
                                if (!any(isnan(color)) && !any(isinf(color))) {
                                    vec2 edge = min(prevUv, 1.0 - prevUv);
                                    float edgeFade = smoothstep(0.0, 0.1, min(edge.x, edge.y));
                                    float travel = length(hitView - startView);
                                    float distFade = 1.0 - smoothstep(maxDistance * 0.75, maxDistance, travel);
                                    float roughFade = 1.0 - smoothstep(maxRoughness * 0.6, maxRoughness, roughness);
                                    float confidence =
                                        clamp(edgeFade * distFade * backFade * roughFade * intensity, 0.0, 1.0);
                                    result = vec4(color, confidence);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    FragColor = result;
}
