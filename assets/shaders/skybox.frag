#version 460
// The view direction of each pixel looks up to two skies (a panorama or a color each) and blends them

#include "textures.glsl"
#include "numbers.glsl"
#include "panorama.glsl"

layout(location = 0) noperspective in vec3 along;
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

vec3 colorOf(Sky sky, PanoramaPlace place) {
  const vec3 seen = panoramaColor(sky.panorama, place, sky.rotation / (2.0 * PI)); // white without one
  return (push.gammaCorrect == 1 ? pow(seen, vec3(2.2)) : seen) * sky.color;
}

void main() {
  const PanoramaPlace place = panoramaPlace(normalize(along)); // the same in both: they are only turned
  vec3 color = colorOf(push.skies[0], place);
  if (push.blend > 0.0)
    color = mix(color, colorOf(push.skies[1], place), push.blend);
  outColor = vec4(color, 1.0);
}
