#version 460
// Image-based lighting, step 1: a face of the environment cube map, from the equirectangular panorama skybox.frag draws

#include "textures.glsl"
#include "numbers.glsl"
#include "panorama.glsl"
#include "cubes.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture panorama;
  int face;
  int toLinear; // 1: its colors are encoded for display
} push;

void main() {
  vec3 color = panoramaColor(push.panorama, panoramaPlace(faceDirection(push.face, uv)), 0.0);
  if (push.toLinear == 1)
    color = pow(color, vec3(2.2));
  outColor = vec4(min(color, vec3(60000.0)), 1.0); // a half float holds up to 65504
}
