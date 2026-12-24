#version 460
// Bloom, second half: each pass enlarges the smaller level with a 3x3 tent filter and adds it (additive blending)
// onto the next larger one, so the glow spreads wide while staying smooth.

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture source;
  vec2 texel; // of the source
} push;

vec3 tap(vec2 at) { return texture(sampler2DOf(push.source), at).rgb; }

void main() {
  // The filter covers four texels of the source along each axis: two reads between texels take all four
  const vec2 at = uv / push.texel - 0.5, f = fract(at), corner = (at - f + 0.5) * push.texel;
  const vec2 low = 0.75 - 0.5 * f, high = 0.25 + 0.5 * f; // what the first two and the last two weigh
  const vec2 before = corner + ((2.0 - f) / (3.0 - 2.0 * f) - 1.0) * push.texel;
  const vec2 after = corner + (f / (1.0 + 2.0 * f) + 1.0) * push.texel;
  const vec3 below = tap(before) * low.x + tap(vec2(after.x, before.y)) * high.x;
  const vec3 above = tap(vec2(before.x, after.y)) * low.x + tap(after) * high.x;
  outColor = vec4(below * low.y + above * high.y, 1.0);
}
