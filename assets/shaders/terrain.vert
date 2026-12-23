#version 460
// A corner of a grid of the ground, lifted to its height

#include "textures.glsl"
#include "frame.glsl"
#include "draw.glsl"
#include "terrain.glsl"
#ifndef DEPTH_ONLY
#define VARYING out
#include "varyings.glsl"
#endif

invariant gl_Position;

float detailAt(vec2 at) {
  const vec2 gap = terrain.corner.xz + at * terrain.spacing - terrain.eye;
  return clamp(log2(max(length(vec3(gap, terrain.away)), 1e-3) / terrain.reach), 0.0, terrain.lastLevel);
}

void main() {
  const vec3 square = terrain.squares.at[gl_InstanceIndex];
  vec2 at = square.xy + vec2(gl_VertexIndex % (TERRAIN_GRID + 1), gl_VertexIndex / (TERRAIN_GRID + 1)) * square.z;
  // Where it is in the grid of its distance's level of detail, sliding into the next one's
  const float level = floor(detailAt(at)), apart = exp2(level);
  at = floor(at / apart) * apart;
  const float slide = clamp((clamp(detailAt(at) - level, 0.0, 1.0) - 0.6) / 0.4, 0.0, 1.0);
  if (level < terrain.lastLevel)
    at = mix(at, floor(at / (apart * 2.0)) * apart * 2.0, slide);

  const vec2 uv = (at + 0.5) / terrain.samples;
  const float height = textureLod(sampler2DOf(terrain.heights), uv, 0.0).r - 32768.0 / 65535.0;
  const vec3 world = terrain.corner + vec3(at.x * terrain.spacing, height * terrain.height, at.y * terrain.spacing);
  gl_Position = frame.viewProjection * vec4(world, 1.0);
#ifndef DEPTH_ONLY
  vPosition = world;
  vNormal = vec3(0.0, 1.0, 0.0); // the fragment shader reads its own from the heights
  vUv = uv;
  vTangent = vec4(0.0);
  vLightmapUv = vec2(0.0);
  vInstance = 0;
#endif
}
