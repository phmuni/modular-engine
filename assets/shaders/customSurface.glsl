// A material's own shader (docs/materials.md, "Custom surface shaders"): what it is given, then its file. It comes
// before the engine's own code, so that no name in it can clash with one there.

float time; // seconds of game time

#ifdef FRAGMENT_STAGE
// Colors are authored values, as the material's: they are made linear for lighting afterwards
struct Surface {
  vec3 albedo;
  float alpha;
  vec3 emission;    // added to the material's own
  float metallic;   // 0 dielectric, 1 metal (the material's value and map)
  float roughness;  // 0 mirror, 1 matte
  float occlusion;  // 1 unoccluded; darkens the light from around only
  float refraction; // 0 to 1, how much a transparent surface bends what is behind it
  vec3 normal;      // world space, after the normal map
  vec2 uv;
  vec3 worldPos;
  vec3 viewDir; // from the surface to the camera
};

bool cutsSoftly = false; // with MSAA: a cut sets how many of the pixel's samples are left
float cutCoverage = 1.0; // what the cuts leave of them

// Cuts the surface away where `value` is below `threshold`, with an edge about a pixel wide when it is soft
void cutBelow(float value, float threshold) {
  if (cutsSoftly)
    cutCoverage = min(cutCoverage, clamp((value - threshold) / max(fwidth(value), 1e-5) + 0.5, 0.0, 1.0));
  else if (value < threshold)
    discard;
}
#else
struct VertexData {
  vec3 position; // world space; change it to move the vertex
  vec3 normal;   // world space
  vec2 uv;
  vec3 localPosition; // in the model's own space (read only)
};
#endif

#include "the material's shader"

#ifdef CUSTOM_HAS_PARAMS
layout(buffer_reference, scalar) readonly buffer CustomParams { Params data; };
#endif
