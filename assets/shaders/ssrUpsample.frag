#version 460
// Brings the reflections (ssr.frag) to the render size, blurred more the rougher the surface: four taps, each weighted
// by how close its depth is to the pixel's

#include "textures.glsl"
#include "depth.glsl"

layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture reflections;
  Texture depthRoughness; // of each of their pixels
  Texture depth;          // the prepass'
  vec2 depthInfo;         // viewDepth's
  int depthScale;         // how many times smaller the reflections are
  float roughest;
} push;

void main() {
  outColor = vec4(0.0);
  const ivec2 pixel = ivec2(gl_FragCoord.xy), last = textureSize(sampler2DOf(push.reflections), 0) - 1;
  const float depth = texelFetch(sampler2DOf(push.depth), pixel, 0).r;
  if (depth >= 1.0 || push.roughest <= 1e-4)
    return;
  const vec2 at = (vec2(pixel) + 0.5) / float(max(push.depthScale, 1)) - 0.5;
  const ivec2 base = ivec2(floor(at)), first = clamp(base, ivec2(0), last);
  const float rough = clamp(texelFetch(sampler2DOf(push.depthRoughness), first, 0).g / push.roughest, 0.0, 1.0);
  const int stride = rough > 0.35 ? 2 : 1;
  const vec2 part = at - vec2(base);
  const vec2 across = mix(vec2(1.0 - part.x, part.x), vec2(0.5), rough * 0.85);
  const vec2 up = mix(vec2(1.0 - part.y, part.y), vec2(0.5), rough * 0.85);
  const float z = viewDepth(push.depthInfo, depth), tolerance = 0.04 * z + 0.04;

  vec4 sum = vec4(0.0); // the colors by how sure they are, and how sure
  float weights = 0.0;
#define TAP(x, y)                                                                                                      \
  {                                                                                                                    \
    const ivec2 tap = clamp(base + ivec2(x, y) * stride, ivec2(0), last);                                              \
    const vec4 found = texelFetch(sampler2DOf(push.reflections), tap, 0);                                              \
    const float apart = (texelFetch(sampler2DOf(push.depthRoughness), tap, 0).r - z) / tolerance;                      \
    const float weight = across[x] * up[y] / (1.0 + apart * apart);                                                    \
    sum += vec4(found.rgb * found.a, found.a) * weight;                                                                \
    weights += weight;                                                                                                 \
  }
  TAP(0, 0) TAP(1, 0) TAP(0, 1) TAP(1, 1)
#undef TAP
  if (sum.a > 1e-5 && weights > 1e-5)
    outColor = vec4(sum.rgb / sum.a, clamp(sum.a / weights, 0.0, 1.0));
}
