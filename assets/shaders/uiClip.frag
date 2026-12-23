#version 460
// The shape the UI is clipped to: how much of each pixel is inside, within the shape there was

#include "ui.glsl"

layout(location = 2) in noperspective vec2 vPlace;
layout(location = 0) out vec4 outInside;

void main() { outInside = vec4(push.inside * texture(sampler2DOf(push.clip), vPlace).r); }
