// Direct light: the lights of a place and how much of each reaches it, and what a surface makes of it
// (Cook-Torrance: GGX distribution, Smith-GGX visibility, Schlick Fresnel).

#include "shadows.glsl"

const float MIN_ROUGHNESS = 0.045; // a perfectly smooth surface would have a highlight smaller than a pixel

struct Surfel {
  vec3 at;
  vec3 flatNormal; // of the surface itself, which shadows are looked up from: a normal map's bumps would miss
  half3 normal;
  half3 toEye;
  half3 albedo;
  half metallic;
  half roughness;
  half occlusion;
  half3 f0; // what it reflects head-on: 4% for a dielectric, its base color for a metal
  half NdotV;
};

// Which cluster of the view's a place is in, from its pixel and how deep it is
uvec2 clusterAt(vec2 pixel, float depth) {
  const ivec2 tile = min(ivec2(pixel * frame.clusterTiles), ivec2(CLUSTER_GRID_X - 1, CLUSTER_GRID_Y - 1));
  const int slice = clamp(int(floor(log2(max(depth, 1e-3)) * frame.clusterSlices.x + frame.clusterSlices.y)), 0,
                          CLUSTER_GRID_Z - 1);
  return frame.clusters.at[(slice * CLUSTER_GRID_Y + tile.y) * CLUSTER_GRID_X + tile.x];
}

// How much of a point or spot light is left `dist` away along `toLight`, without its shadow: 1 / (1 + (d / (range /
// 25))^2), taken to exactly 0 at its range by (1 - (d / range)^4)^2, and its cone (lightAttenuation of
// clusteredLights.h does the same)
float lightLeft(LightData light, vec3 toLight, float dist) {
  const float ratio = dist * light.inverseRange, ratio2 = ratio * ratio;
  const float window = max(1.0 - ratio2 * ratio2, 0.0), core = ratio * LIGHT_CORES;
  const float cone = clamp(dot(toLight, light.toLight) * light.coneScale + light.coneOffset, 0.0, 1.0);
  return window * window / (1.0 + core * core) * cone;
}

// The reflected share of a light from `toLight`, times its cosine
half3 reflectedLight(Surfel s, half3 toLight, half NdotL) {
  const vec3 between = normalize(vec3(toLight) + vec3(s.toEye));
  const half VdotH = half(max(dot(between, vec3(s.toEye)), 0.0));
  const half away = half(1.0) - VdotH, away2 = away * away;
  const half3 fresnel = s.f0 + (half(1.0) - s.f0) * (away2 * away2 * away);

  // A highlight's peak does not fit in 16 bits
  const float a = float(s.roughness) * float(s.roughness), a2 = a * a;
  const float NdotH = max(dot(vec3(s.normal), between), 0.0);
  const float spread = NdotH * NdotH * (a2 - 1.0) + 1.0;
  const float l = float(NdotL), v = float(s.NdotV);
  const float shade = l * sqrt(v * v * (1.0 - a2) + a2) + v * sqrt(l * l * (1.0 - a2) + a2);
  const half highlight = half(min(a2 / (PI * spread * spread) * 0.5 / max(shade, 1e-5) * l, 65000.0));

  const half3 diffuse = (half(1.0) - fresnel) * (half(1.0) - s.metallic) * s.albedo * half(1.0 / PI);
  return diffuse * NdotL + fresnel * highlight;
}

// Faces away, out of range, out of the cone: only what is left has its shadow, the costly part, looked up
vec3 lampLight(LightData light, Surfel s, Lightmap map) {
  const vec3 ray = light.position - s.at;
  const float dist = length(ray);
  const vec3 toLight = ray / max(dist, 1e-6);
  const half NdotL = half(dot(vec3(s.normal), toLight));
  const float left = lightLeft(light, toLight, dist);
  if (NdotL <= half(0.0) || left <= 0.0)
    return vec3(0.0);
  return vec3(reflectedLight(s, half3(toLight), NdotL)) * light.radiance *
         (left * (1.0 - pointShadow(light, s.at, s.flatNormal, dist, map)));
}

// `sun`: the directional light the cascades are of. Another one has only what was baked
vec3 directionalLight(LightData light, Surfel s, Lightmap map, bool sun) {
  const half NdotL = half(dot(vec3(s.normal), light.toLight));
  if (NdotL <= half(0.0))
    return vec3(0.0);
  float shadow = bakedShadow(light.bakedShadow, map);
  if (sun) {
    float reach;
    const float now = sunShadow(s.at, s.flatNormal, reach);
    shadow = max(now, shadow * (1.0 - reach));
  }
  return vec3(reflectedLight(s, half3(light.toLight), NdotL)) * light.radiance * (1.0 - shadow);
}
