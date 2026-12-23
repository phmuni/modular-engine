#version 460
// A layer of the UI over another, whole or in part

#include "textures.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture source;
  Texture mask; // the source times its alpha; none: as it is
  Texture clip; // how much of each pixel is seen; none: all of it
  vec2 from;    // the part of the source that is drawn, and its size
  vec2 size;
  float opacity;
} push;

void main() {
  outColor = texture(sampler2DOf(push.source), push.from + uv * push.size) * push.opacity;
  outColor *= texture(sampler2DOf(push.mask), uv).a * texture(sampler2DOf(push.clip), uv).r;
}
