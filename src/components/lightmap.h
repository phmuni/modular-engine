#pragma once
// Lightmap: on any entity of a scene, says that the scene's static models (Model::staticMode) get lightmaps when the
// lighting is baked (Engine::bakeLighting), and how. A lightmap is a texture holding the light each spot of a surface
// gets: what the mixed lights bounce and all of what the baked ones give (LightMode), with where the mixed lights' shadows
// fall. Without one, the bake only fills the light probe volumes, and baked lights shine as real-time ones.

#include <string>

struct Lightmap {
  float texelsPerUnit = 4.0f; // resolution: texels along a world unit (Model::lightmapScale multiplies it)
  int samples = 256;          // light paths per texel: more is smoother and slower
  int bounces = 3;
  float intensity = 1.0f;
  std::string bakedPath; // relative to assets/ like other assets; empty: not baked
};
