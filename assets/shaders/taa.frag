#version 460
// Temporal antialiasing (see taa.h): this frame's picture, drawn shifted by a part of a pixel, blended into the picture
// gathered over the frames before it, which is first moved to where each thing is now and kept to what is around it

#include "textures.glsl"
#include "depth.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  mat4 reproject; // from this frame's picture (its shift included) to the last one's
  Texture scene;
  Texture depth;
  Texture motion;        // what moved on its own (motion.frag); past 100 where nothing did. None: nothing did at all
  Texture history;       // the picture so far; none: this is the first
  Texture previousDepth; // the last frame's scene depth, to know what was hidden then; none: not known
  vec2 depthInfo;        // viewDepth's, for this frame and the last one
  vec2 previousDepthInfo;
  vec2 shift; // this frame's, in pixels
  vec2 size;  // of the picture
} push;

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
  vec2 size = vec2(textureSize(sampler2DOf(push.history), 0));
  vec2 position = uv * size;
  vec2 center = floor(position - 0.5) + 0.5;
  vec2 f = position - center;
  vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
  vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
  vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
  vec2 w3 = f * f * (-0.5 + 0.5 * f);
  vec2 w12 = w1 + w2;
  vec2 at0 = (center - 1.0) / size, at3 = (center + 2.0) / size, at12 = (center + w2 / w12) / size;
  vec3 sum = textureLod(sampler2DOf(push.history), vec2(at12.x, at0.y), 0.0).rgb * (w12.x * w0.y) +
             textureLod(sampler2DOf(push.history), vec2(at0.x, at12.y), 0.0).rgb * (w0.x * w12.y) +
             textureLod(sampler2DOf(push.history), at12, 0.0).rgb * (w12.x * w12.y) +
             textureLod(sampler2DOf(push.history), vec2(at3.x, at12.y), 0.0).rgb * (w3.x * w12.y) +
             textureLod(sampler2DOf(push.history), vec2(at12.x, at3.y), 0.0).rgb * (w12.x * w3.y);
  float weights = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
  return max(sum / weights, vec3(0.0));
}

void main() {
  ivec2 renderSize = textureSize(sampler2DOf(push.scene), 0);
  vec2 outputSize = push.size;
  vec2 scale = vec2(renderSize) / outputSize;
  vec2 invScale = outputSize / vec2(renderSize);
  // Output pixel center in unjittered render-texel coordinates (at 1:1 this equals ivec2(gl_FragCoord.xy))
  vec2 renderCenter = gl_FragCoord.xy * scale - 0.5;
  ivec2 base = clamp(ivec2(floor(renderCenter + 0.5)), ivec2(0), renderSize - 1);

  // What is here now, and how varied it is around (weighted by distance in output pixels so TAAU sharpens)
  vec3 sum = vec3(0.0), squares = vec3(0.0), current = vec3(0.0);
  float weights = 0.0;
  for (int y = -1; y <= 1; ++y) {
    for (int x = -1; x <= 1; ++x) {
      ivec2 samplePixel = clamp(base + ivec2(x, y), ivec2(0), renderSize - 1);
      vec3 raw = texelFetch(sampler2DOf(push.scene), samplePixel, 0).rgb;
      if (any(isnan(raw)) || any(isinf(raw)))
        raw = vec3(0.0);
      vec3 color = pack(raw);
      sum += color;
      squares += color * color;
      // Where this render texel actually sampled the unjittered scene, measured in output pixels
      vec2 away = ((vec2(base + ivec2(x, y)) - push.shift) - renderCenter) * invScale;
      float weight = exp(-2.29 * dot(away, away));
      current += color * weight;
      weights += weight;
    }
  }
  current /= max(weights, 1e-5);
  if (push.history.id == 0u) {
    outColor = vec4(unpack(current), 1.0);
    return;
  }

  // How it moved: the nearest thing around decides, so that an edge moves with what it is the edge of
  ivec2 nearest = base;
  float centerDepth = texelFetch(sampler2DOf(push.depth), base, 0).r;
  float depth = centerDepth;
  for (int i = 0; i < 4; ++i) {
    ivec2 at = clamp(base + ivec2((i & 1) * 2 - 1, (i & 2) - 1), ivec2(0), renderSize - 1);
    float other = texelFetch(sampler2DOf(push.depth), at, 0).r;
    if (other < depth) {
      depth = other;
      nearest = at;
    }
  }
  vec2 motion = push.motion.id == 0u ? vec2(0.0) : texelFetch(sampler2DOf(push.motion), nearest, 0).rg;
  bool cameraOnly = push.motion.id == 0u || abs(motion.x) > 100.0;
  if (cameraOnly) { // only the camera's
    vec2 uv = (vec2(nearest) + 0.5) / vec2(renderSize);
    vec4 before = push.reproject * vec4(uv * 2.0 - 1.0, depth, 1.0);
    motion = (uv - push.shift / vec2(renderSize)) - (before.xy / before.w * 0.5 + 0.5);
  }
  vec2 from = uv - motion;
  if (any(lessThan(from, vec2(0.0))) || any(greaterThan(from, vec2(1.0)))) { // it was out of the picture
    outColor = vec4(unpack(current), 1.0);
    return;
  }

  // Disocclusion check: compare this pixel's expected previous linear depth against the 2x2 range of the last frame
  bool disoccluded = false;
  if (push.previousDepth.id != 0u) {
    ivec2 prevSize = textureSize(sampler2DOf(push.previousDepth), 0);
    vec2 prevPos = from * vec2(prevSize) - 0.5;
    ivec2 p0 = clamp(ivec2(floor(prevPos)), ivec2(0), prevSize - 1);
    ivec2 p1 = min(p0 + ivec2(1), prevSize - 1);
    float d00 = texelFetch(sampler2DOf(push.previousDepth), p0, 0).r;
    float d10 = texelFetch(sampler2DOf(push.previousDepth), ivec2(p1.x, p0.y), 0).r;
    float d01 = texelFetch(sampler2DOf(push.previousDepth), ivec2(p0.x, p1.y), 0).r;
    float d11 = texelFetch(sampler2DOf(push.previousDepth), p1, 0).r;
    const float SKY = 0.99999;
    if (centerDepth >= SKY) {
      float maxD = max(max(d00, d10), max(d01, d11));
      disoccluded = maxD < SKY;
    } else {
      float minD = min(min(d00, d10), min(d01, d11));
      if (minD >= SKY) {
        disoccluded = true;
      } else {
        float expectedZ;
        if (cameraOnly) {
          vec2 centerUv = (vec2(base) + 0.5) / vec2(renderSize);
          vec4 beforeCenter = push.reproject * vec4(centerUv * 2.0 - 1.0, centerDepth, 1.0);
          expectedZ = viewDepth(push.previousDepthInfo, beforeCenter.z / beforeCenter.w);
        } else {
          expectedZ = viewDepth(push.depthInfo, centerDepth);
        }
        float z00 = d00 < SKY ? viewDepth(push.previousDepthInfo, d00) : 1e9;
        float z10 = d10 < SKY ? viewDepth(push.previousDepthInfo, d10) : 1e9;
        float z01 = d01 < SKY ? viewDepth(push.previousDepthInfo, d01) : 1e9;
        float z11 = d11 < SKY ? viewDepth(push.previousDepthInfo, d11) : 1e9;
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
  float motionPixels = length(motion * outputSize);
  float baseAlpha = mix(0.1, 0.25, clamp(motionPixels / 8.0, 0.0, 1.0));
  // When upscaling, weight by how close a render sample landed to this output pixel this frame
  float coverage = clamp(weights, 0.0, 1.0);
  float alpha = disoccluded ? 1.0 : baseAlpha * coverage;
  outColor = vec4(unpack(mix(history, current, alpha)), 1.0);
}
