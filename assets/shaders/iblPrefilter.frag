#version 460
// Image-based lighting, step 3: one mip level of the pre-filtered specular cube map, for one roughness: the environment
// blurred by the GGX lobe of that roughness (GGX importance sampling, with N = V = R).

#include "textures.glsl"
#include "numbers.glsl"
#include "cubes.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture environment;
  int face;
  float roughness;
  float environmentSize; // texels along an edge of the environment's level 0
  float targetSize;      // texels along an edge of the level being drawn
} push;

const int SAMPLES = 64;

void main() {
  const vec3 n = faceDirection(push.face, uv);
  if (push.roughness < 0.001) {
    // A mirror: the environment itself, from the mip level that matches this level's texels
    const float level = max(log2(push.environmentSize / push.targetSize), 0.0);
    outColor = vec4(textureLod(samplerCubeOf(push.environment), n, level).rgb, 1.0);
    return;
  }
  const mat3 axes = around(n);
  const float a = push.roughness * push.roughness, a2 = a * a;
  vec3 sum = vec3(0.0);
  float weight = 0.0;
  for (int i = 0; i < SAMPLES; ++i) {
    const vec3 between = ggxHalfVector(hammersley(i, SAMPLES), a2);
    const float NdotL = 2.0 * between.z * between.z - 1.0;
    if (NdotL <= 0.0)
      continue;
    const vec3 toLight = axes * vec3(2.0 * between.z * between.xy, NdotL);
    const float d = between.z * between.z * (a2 - 1.0) + 1.0;
    // The distribution * NdotH / (4 * VdotH), with V = N
    const float level = sampleLevel(a2 / (PI * d * d) / 4.0, SAMPLES, push.environmentSize);
    sum += textureLod(samplerCubeOf(push.environment), toLight, level).rgb * NdotL;
    weight += NdotL;
  }
  outColor = vec4(sum / max(weight, 1e-4), 1.0);
}
