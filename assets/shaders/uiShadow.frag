#version 460
// The shape of a layer in one color, moved: its shadow before the blur

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture source;
  vec2 move;
  vec2 low, high; // of the region it is read in
  vec4 color;
} push;

void main() {
  const vec2 at = uv - push.move;
  const vec2 inside = step(push.low, at) * step(at, push.high);
  outColor = push.color * (texture(sampler2DOf(push.source), at).a * inside.x * inside.y);
}
