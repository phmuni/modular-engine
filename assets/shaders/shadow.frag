#version 460
// Only for materials with their own shader (customSurface.glsl): what surface() cuts away leaves a hole in the shadow,
// and so does a low alpha, but in files with `#pragma blend`: a see-through surface keeps its shadow. The material's
// textures are not read here: the surface comes white, with an alpha of 1.

#include "textures.glsl"
#include "numbers.glsl"
#define FRAGMENT_STAGE
#include "customSurface.glsl"
#include "frame.glsl"
#include "draw.glsl"
#define VARYING in
#include "varyings.glsl"
#include "look.glsl"
#include "customLook.glsl"

void main() {
  const vec3 normal = normalize(vNormal);
  Look look = Look(vPosition, normal, normal, vUv, vec3(1.0), 1.0, 0.0, 0.5, 1.0, 0.0, vec3(0.0));
  customLook(look, normalize(frame.eye - vPosition), false);
#ifndef CUSTOM_BLEND
  if (look.alpha < 0.5)
    discard;
#endif
}
