#version 460

#include "textures.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  layout(offset = 24) Texture picture; // after imgui.vert's
} push;

void main() { outColor = vColor * texture(sampler2DOf(push.picture), vUv); }
