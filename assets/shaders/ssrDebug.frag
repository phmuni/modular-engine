#version 460
// The screen-space reflections alone, for tuning them in the editor

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture image;
} push;

void main() {
  const vec4 found = texture(sampler2DOf(push.image), uv);
  const vec3 color = max(found.rgb * found.a, vec3(0.0));
  outColor = vec4(pow(color / (1.0 + color), vec3(1.0 / 2.2)), 1.0);
}
