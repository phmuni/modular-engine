// Direct light: the lights of a place and how much of each reaches it, and what a surface makes of it
// (Cook-Torrance: GGX distribution, Smith-GGX visibility, Schlick Fresnel).

#include "look.glsl"
#include "shadows.glsl"

const float MIN_ROUGHNESS = 0.045; // a perfectly smooth surface would have a highlight smaller than a pixel

// A place of a surface to light, with what is the same for all its lights worked out once
struct Surfel {
  vec3 at;
  vec3 flatNormal; // of the surface itself, which shadows are looked up from: a normal map's bumps would miss
  vec3 normal;
  vec3 toEye;
  half3 diffuse; // the color it scatters: none for a metal
  half3 f0;      // what it reflects head-on: 4% for a dielectric, its base color for a metal
  half roughness;
  half occlusion;
  float NdotV;
  float facesEye; // the same before it was kept above 0
  float alpha2;   // roughness^4
  float eyeShade; // the eye's part of the visibility
};

Surfel surfelOf(Look look, vec3 albedo, vec3 toEye, float occlusion) {
  Surfel s;
  s.at = look.at;
  s.flatNormal = look.flatNormal;
  s.normal = look.normal;
  s.toEye = toEye;
  s.diffuse = half3(albedo * (1.0 - look.metallic));
  s.f0 = half3(mix(vec3(0.04), albedo, look.metallic));
  const float roughness = max(look.roughness, MIN_ROUGHNESS);
  s.roughness = half(roughness);
  s.occlusion = half(occlusion);
  s.facesEye = dot(look.normal, toEye);
  s.NdotV = max(s.facesEye, 1e-3);
  s.alpha2 = roughness * roughness * roughness * roughness;
  s.eyeShade = sqrt(s.NdotV * s.NdotV * (1.0 - s.alpha2) + s.alpha2);
  return s;
}

// Which cluster of the view's a place is in, from its pixel and how deep it is
uvec2 clusterAt(vec2 pixel, float depth) {
  const ivec2 tile = min(ivec2(pixel * frame.clusterTiles), ivec2(CLUSTER_GRID_X - 1, CLUSTER_GRID_Y - 1));
  const int slice = clamp(int(floor(log2(max(depth, 1e-3)) * frame.clusterSlices.x + frame.clusterSlices.y)), 0,
                          CLUSTER_GRID_Z - 1);
  return frame.clusters.at[(slice * CLUSTER_GRID_Y + tile.y) * CLUSTER_GRID_X + tile.x];
}

// How much of a point or spot light is left at the square of (distance / range), below 1, along `toLight`, without its
// shadow: 1 / (1 + (d / (range / 25))^2), taken to exactly 0 at its range by (1 - (d / range)^4)^2, and its cone
// (lightAttenuation of clusteredLights.h does the same). `lamp`: from a cluster's list.
half4 lampFalloff(half4 ratio2) {
  const half4 window = half(1.0) - ratio2 * ratio2;
  return window * window / (half(1.0) + ratio2 * half(LIGHT_CORES * LIGHT_CORES));
}
half lampFalloff(half ratio2) {
  const half window = half(1.0) - ratio2 * ratio2;
  return window * window / (half(1.0) + ratio2 * half(LIGHT_CORES * LIGHT_CORES));
}

half lampLeft(uint lamp, vec3 toLight, half ratio2) {
  half left = lampFalloff(ratio2);
  if ((lamp & LAMP_HAS_CONE) != 0u) {
    const LightData light = frame.lampDetails.at[lamp & LAMP_NUMBER];
    left *= half(clamp(dot(toLight, light.toLight) * light.coneScale + light.coneOffset, 0.0, 1.0));
  }
  return left;
}

// The reflected share of a light from `toLight`, times its cosine. The vector between the light and the eye is never
// needed whole: its length and its cosines come from those of the two.
half3 reflectedLight(Surfel s, vec3 toLight, float NdotL) {
  const float LdotV = dot(toLight, s.toEye), inverse = inversesqrt(max(2.0 + 2.0 * LdotV, 1e-6));
  const half away = half(1.0 - (1.0 + LdotV) * inverse), away2 = away * away;
  const half3 fresnel = s.f0 + (half(1.0) - s.f0) * (away2 * away2 * away);

  const float NdotH = clamp((NdotL + s.facesEye) * inverse, 0.0, 1.0);
  const float spread = NdotH * NdotH * (s.alpha2 - 1.0) + 1.0;
  const float shade = NdotL * s.eyeShade + s.NdotV * sqrt(NdotL * NdotL * (1.0 - s.alpha2) + s.alpha2);
  // A highlight's peak does not fit in 16 bits
  const half highlight = half(min(s.alpha2 * NdotL * (0.5 / PI) / (spread * spread * max(shade, 1e-5)), 65000.0));

  return ((half(1.0) - fresnel) * s.diffuse * half(1.0 / PI)) * half(NdotL) + fresnel * highlight;
}

// Faces away, out of range, out of the cone: only what is left has its shadow, the costly part, looked up
// `lamps`: frame.lamps, read once for the whole loop: the driver reads it again for each lamp otherwise
vec3 lampLight(uint lamp, LampList lamps, Surfel s, Lightmap map) {
  const vec4 place = lamps.at[lamp & LAMP_NUMBER].place;
  const vec3 ray = place.xyz - s.at;
  const float square = dot(ray, ray), ratio2 = square * place.w * place.w;
  const float facing = dot(s.normal, ray);
  if (ratio2 >= 1.0 || facing <= 0.0)
    return vec3(0.0);
  const float inverse = inversesqrt(max(square, 1e-12));
  const vec3 toLight = ray * inverse;
  const half left = lampLeft(lamp, toLight, half(ratio2));
  if (left <= half(0.0))
    return vec3(0.0);
  vec3 light = vec3(reflectedLight(s, toLight, facing * inverse) * left) *
               lamps.at[lamp & LAMP_NUMBER].radiance.rgb;
  if ((lamp & LAMP_HAS_SHADOW) != 0u)
    light *= 1.0 - pointShadow(frame.lampDetails.at[lamp & LAMP_NUMBER], s.at, s.flatNormal, square * inverse, map);
  return light;
}

// `sun`: the directional light the cascades are of. Another one has only what was baked
vec3 directionalLight(LightData light, Surfel s, Lightmap map, bool sun) {
  const float NdotL = dot(s.normal, light.toLight);
  if (NdotL <= 0.0)
    return vec3(0.0);
  float shadow = bakedShadow(light.bakedShadow, map);
  if (sun) {
    float reach;
    const float now = sunShadow(s.at, s.flatNormal, reach);
    shadow = max(now, shadow * (1.0 - reach));
  }
  return vec3(reflectedLight(s, light.toLight, NdotL)) * light.radiance * (1.0 - shadow);
}
