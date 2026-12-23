#version 460
// The filters that change a layer's colors (brightness, contrast, sepia...), as a matrix whose last column is added.
// The colors have their alpha multiplied in, so what is added is too.

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  mat4 colors;
  Texture source;
} push;

void main() {
  const vec4 color = texture(sampler2DOf(push.source), uv);
  outColor = vec4((push.colors * color).rgb, color.a);
}
