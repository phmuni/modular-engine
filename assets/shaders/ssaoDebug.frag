#version 460
// The ambient occlusion alone, as grey (white: nothing occludes), for tuning it in the editor

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture image;
} push;

void main() { outColor = vec4(texture(sampler2DOf(push.image), uv).rrr, 1.0); }
