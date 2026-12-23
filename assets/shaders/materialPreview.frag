#version 460
// The editor's material preview (materialPreview.h): the material on a sphere, lit by a fixed studio (two lights and a
// soft gradient around), so it looks the same in any scene

#include "textures.glsl"
#include "numbers.glsl"
#ifdef CUSTOM_SURFACE
#define FRAGMENT_STAGE
#include "customSurface.glsl"
#endif
#include "frame.glsl"
#include "draw.glsl"
#define VARYING in
#include "varyings.glsl"
#include "look.glsl"
#include "materialLook.glsl"
#ifdef CUSTOM_SURFACE
#include "customLook.glsl"
#endif
#include "lighting.glsl"
#include "environment.glsl"
#include "display.glsl"

layout(location = 0) out vec4 outColor;

// The studio around: a bright top, a darker floor, and a wide soft box behind the camera's left for metals to show
vec3 studio(vec3 dir, float blur) {
  float up = dir.y * 0.5 + 0.5;
  vec3 sharp = mix(vec3(0.10, 0.10, 0.11), vec3(0.85, 0.88, 0.95), smoothstep(0.35, 0.75, up));
  float box = smoothstep(0.75, 0.95, dot(dir, normalize(vec3(-0.6, 0.45, 0.65))));
  sharp += vec3(2.5) * box;
  vec3 soft = mix(vec3(0.16, 0.16, 0.17), vec3(0.6, 0.62, 0.68), up);
  return mix(sharp, soft, blur);
}

// A light of the studio: `radiance` as a Light's color * intensity
vec3 studioLight(Surfel s, vec3 toLight, vec3 radiance) {
  const half NdotL = half(max(dot(vec3(s.normal), toLight), 0.0));
  return vec3(reflectedLight(s, half3(toLight), NdotL)) * radiance;
}

void main() {
  Look look = readLook();
  const vec3 toEye = normalize(frame.eye - look.at);
#ifdef CUSTOM_SURFACE
  customLook(look, toEye, false);
#endif
  if (look.alpha < draw.alphaCutoff)
    discard;

  const vec3 albedo = toLinear(1, look.color);
  vec3 color = albedo;
  if ((draw.material.data.flags & UNLIT) == 0u) {
    Surfel s;
    s.at = look.at;
    s.flatNormal = look.flatNormal;
    s.normal = half3(look.normal);
    s.toEye = half3(toEye);
    s.albedo = half3(albedo);
    s.metallic = half(look.metallic);
    s.roughness = half(max(look.roughness, MIN_ROUGHNESS));
    s.occlusion = half(look.occlusion);
    s.f0 = half3(mix(vec3(0.04), albedo, look.metallic));
    s.NdotV = half(max(dot(look.normal, toEye), 1e-3));
    color = studioLight(s, normalize(vec3(-0.5, 0.8, 0.6)), vec3(2.6, 2.5, 2.35)) +
            studioLight(s, normalize(vec3(0.8, 0.2, -0.6)), vec3(0.9, 1.0, 1.2));
    const vec2 brdf = environmentBrdf(look.roughness, float(s.NdotV));
    color += (albedo * (1.0 - look.metallic) * studio(look.normal, 1.0) +
              studio(reflect(-toEye, look.normal), look.roughness) * (vec3(s.f0) * brdf.x + brdf.y)) * look.occlusion;
  }
#ifdef TRANSPARENT
  const float alpha = look.alpha; // over the panel behind
#else
  const float alpha = 1.0;
#endif
  outColor = vec4(displayed(1, color + look.emission), alpha);
}
