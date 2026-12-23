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

vec3 tap(float x, float y) { return texture(sampler2DOf(push.source), uv + vec2(x, y) * push.texel).rgb; }

void main() {
  const vec3 sides = tap(-1.0, 0.0) + tap(1.0, 0.0) + tap(0.0, -1.0) + tap(0.0, 1.0);
  const vec3 corners = tap(-1.0, -1.0) + tap(1.0, -1.0) + tap(-1.0, 1.0) + tap(1.0, 1.0);
  outColor = vec4((tap(0.0, 0.0) * 4.0 + sides * 2.0 + corners) / 16.0, 1.0);
}
