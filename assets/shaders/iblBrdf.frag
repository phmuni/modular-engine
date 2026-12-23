#version 460
// Image-based lighting: the split-sum environment BRDF lookup table. x = NdotV, y = roughness; the result is the scale
// and bias applied to F0 (specular reflectance = F0 * r + g). Made once per run.

#include "numbers.glsl"
#include "cubes.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

const int SAMPLES = 128;

void main() {
  const float NdotV = max(uv.x, 1e-3), roughness = max(uv.y, 0.02);
  const vec3 toEye = vec3(sqrt(1.0 - NdotV * NdotV), 0.0, NdotV);
  const float a = roughness * roughness, a2 = a * a;
  vec2 sum = vec2(0.0);
  for (int i = 0; i < SAMPLES; ++i) {
    const vec3 between = ggxHalfVector(hammersley(i, SAMPLES), a2);
    const float NdotL = 2.0 * dot(toEye, between) * between.z - toEye.z;
    if (NdotL <= 0.0)
      continue;
    // Smith-GGX visibility (the height-correlated form the lit shader uses), over the sampling density
    const float VdotH = clamp(dot(toEye, between), 0.0, 1.0);
    const float shade = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2) + NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    const float weight = 0.5 / max(shade, 1e-5) * NdotL * 4.0 * VdotH / max(between.z, 1e-4);
    const float fresnel = pow(1.0 - VdotH, 5.0);
    sum += vec2(1.0 - fresnel, fresnel) * weight;
  }
  outColor = vec4(sum / float(SAMPLES), 0.0, 1.0);
}
