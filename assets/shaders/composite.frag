#version 460
// Final pass: the display image (tone mapped scene and particles) plus the bloom, onto the screen

#include "textures.glsl"
#include "display.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture display;
  Texture bloom; // none: without it
  float bloomStrength;
  int gammaCorrect;
} push;

void main() {
  vec3 color = texture(sampler2DOf(push.display), uv).rgb;
  if (push.bloom.id != 0u)
    color = withBloom(push.gammaCorrect, color, texture(sampler2DOf(push.bloom), uv).rgb * push.bloomStrength);
  outColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
