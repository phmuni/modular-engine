#version 460
// One direction of a Gaussian blur of a layer, reading nothing outside its region

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

const int kWeights = 4; // the pixel's own, and those of the three on each side

layout(push_constant, scalar) uniform Push {
  Texture source;
  vec2 texel; // a step in the direction
  vec2 low, high;
  float weights[kWeights];
} push;

void main() {
  outColor = vec4(0.0);
  for (int i = 1 - kWeights; i < kWeights; ++i) {
    const vec2 at = uv + float(i) * push.texel;
    const vec2 inside = step(push.low, at) * step(at, push.high);
    outColor += texture(sampler2DOf(push.source), at) * (inside.x * inside.y * push.weights[abs(i)]);
  }
}
