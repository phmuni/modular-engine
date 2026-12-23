#version 460
// Image-based lighting, step 2: the diffuse irradiance cube map. Each texel is the average of the environment over the
// cosine-weighted hemisphere around its direction (that is, irradiance / PI: the lit shader multiplies it by the
// albedo).

#include "textures.glsl"
#include "numbers.glsl"
#include "cubes.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

layout(push_constant, scalar) uniform Push {
  Texture environment;
  int face;
  float environmentSize; // texels along an edge of the environment's level 0
} push;

const int SAMPLES = 128;

void main() {
  const mat3 axes = around(faceDirection(push.face, uv));
  vec3 sum = vec3(0.0);
  for (int i = 0; i < SAMPLES; ++i) {
    const vec2 xi = hammersley(i, SAMPLES);
    const float phi = 2.0 * PI * xi.x, cosTheta = sqrt(1.0 - xi.y);
    const vec3 direction = axes * vec3(vec2(cos(phi), sin(phi)) * sqrt(xi.y), cosTheta);
    const float level = sampleLevel(cosTheta / PI, SAMPLES, push.environmentSize);
    sum += textureLod(samplerCubeOf(push.environment), direction, level).rgb;
  }
  outColor = vec4(sum / float(SAMPLES), 1.0);
}
