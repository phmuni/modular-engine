#version 460
// The view direction of each pixel looks up to two skies (a panorama or a color each) and blends them

#include "textures.glsl"
#include "numbers.glsl"
#include "panorama.glsl"

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 outColor;

struct Sky {
  Texture panorama; // none: the color
  vec3 color;       // else what multiplies it
  float rotation;   // radians around +Y
};
layout(push_constant, scalar) uniform Push {
  mat4 inverseViewProjection; // of the camera's rotation only: the sky does not move with the camera
  Sky skies[2];
  float blend; // 0 the first alone, 1 the second alone
  int gammaCorrect;
} push;

vec3 colorOf(Sky sky, vec3 direction) {
  const float c = cos(sky.rotation), s = sin(sky.rotation);
  const vec3 turned = vec3(c * direction.x + s * direction.z, direction.y, -s * direction.x + c * direction.z);
  const vec3 seen = panoramaColor(sky.panorama, turned); // white without one
  return (push.gammaCorrect == 1 ? pow(seen, vec3(2.2)) : seen) * sky.color;
}

void main() {
  const vec4 far = push.inverseViewProjection * vec4(ndc, 1.0, 1.0);
  const vec3 direction = normalize(far.xyz / far.w);
  vec3 color = colorOf(push.skies[0], direction);
  if (push.blend > 0.0)
    color = mix(color, colorOf(push.skies[1], direction), push.blend);
  outColor = vec4(color, 1.0);
}
