#version 460
// Volumetric fog (see volumetricFog.h): the ray from the camera to what is seen is walked through the air, adding at
// each step the light that is turned toward the camera there. The picture is half the size of the scene.

#include "textures.glsl"
#include "numbers.glsl"
#include "depth.glsl"
#include "frame.glsl"

layout(location = 0) out vec4 outColor; // the light the air adds; alpha: how much it hides of what is behind
layout(location = 1) out float outDepth; // how far the pixel is, for the blur

layout(push_constant, scalar) uniform Push {
  Frame pass;
  Texture depth; // the scene's
  int steps;
  vec3 color;
  float forward; // how much of the light goes on the way it was going
  vec3 ambient;  // the light from everywhere
  int turn;      // changes the pattern of the steps while the image is gathered over several frames (TAA)
} push;
#define frame push.pass.data

#include "lighting.glsl"

// How much light that comes from one direction is turned to another (Henyey-Greenstein; 1 for evenly to all)
float turned(float cosine) {
  const float g = push.forward;
  return (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * cosine, 1e-4), 1.5);
}

// What a directional light gives the air along the ray, where nothing is in its way
vec3 sunLight(LightData sun, vec3 ray) { return sun.radiance / (4.0 * PI) * turned(dot(ray, sun.toLight)); }

float sunReaches(vec3 at, float depth) {
  for (int i = 0; frame.sunHasShadow == 1 && i < SHADOW_CASCADES; ++i)
    if (depth < frame.cascades[i].end)
      return cascadeLit(i, cascadePlace(i, at));
  return 1.0;
}

// The light of the lamps around a place that turns toward the camera, which looks along `ray`
vec3 lampsLight(vec3 at, vec3 ray, float depth) {
  vec3 sum = vec3(0.0);
  const uvec2 cluster = clusterAt(gl_FragCoord.xy * 2.0, depth);
  for (uint k = 0u; k < cluster.y; ++k) {
    const uint lamp = frame.clusterLamps.at[cluster.x + k];
    const vec4 place = frame.lamps.at[lamp & LAMP_NUMBER].place;
    const vec3 away = place.xyz - at;
    const float square = dot(away, away), ratio2 = square * place.w * place.w;
    if (ratio2 >= 1.0)
      continue;
    const vec3 toLight = away * inversesqrt(max(square, 1e-8));
    float left = float(lampLeft(lamp, toLight, half(ratio2)));
    if (left <= 0.0)
      continue;
    if ((lamp & LAMP_HAS_SHADOW) != 0u) {
      const LightData light = frame.lampDetails.at[lamp & LAMP_NUMBER];
      if (light.shadowSlot >= 0 && square < light.shadowFar * light.shadowFar)
        left *= pointLit(light, -away);
    }
    sum += frame.lamps.at[lamp & LAMP_NUMBER].radiance.rgb / (4.0 * PI) * left * turned(dot(ray, toLight));
  }
  return sum;
}

void main() {
  const ivec2 size = textureSize(sampler2DOf(push.depth), 0);
  const ivec2 pixel = min(ivec2(gl_FragCoord.xy) * 2, size - 1);
  const float stored = texelFetch(sampler2DOf(push.depth), pixel, 0).r;
  const vec4 info = vec4(1.0 / frame.projection[0][0], 1.0 / frame.projection[1][1], frame.projection[2][2],
                         frame.projection[3][2]);
  outDepth = viewDepth(info.zw, stored);

  const vec3 along = vec3(((vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0) * info.xy, -1.0); // one unit of depth
  const float perDepth = length(along);
  const vec3 ray = transpose(mat3(frame.view)) * along / perDepth;
  const float end = stored >= 1.0 ? frame.air.reach : min(outDepth * perDepth, frame.air.reach);

  // Where in its step each pixel looks: a 4x4 pattern, which the blur averages out
  const float pattern[16] =
    float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
  const ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
  const float start = fract((pattern[cell.y * 4 + cell.x] + 0.5) / 16.0 + float(push.turn) * 0.61803399);

  // The first directional light has shadows; the others reach everywhere, as the ambient does
  const vec3 sun = frame.directionalCount > 0 ? sunLight(frame.directionalLights.at[0], ray) : vec3(0.0);
  vec3 everywhere = push.ambient;
  for (int i = 1; i < frame.directionalCount; ++i)
    everywhere += sunLight(frame.directionalLights.at[i], ray);

  vec3 light = vec3(0.0);
  float left = 1.0, to = 0.0;
  for (int i = 0; i < push.steps && left >= 0.005; ++i) {
    // Short steps near the camera, longer ones away
    const float from = to, part = float(i + 1) / float(push.steps);
    to = part * sqrt(part) * end;
    const float dist = mix(from, to, start), depth = dist / perDepth;
    const vec3 at = frame.eye + ray * dist;
    const float density = airDensity(frame.air, at.y);
    if (density < 1e-6)
      continue;
    // What is lit along the step and gets through the rest of it
    const float through = exp(-density * (to - from));
    vec3 here = everywhere + lampsLight(at, ray, depth);
    if (frame.directionalCount > 0)
      here += sun * sunReaches(at, depth);
    light += left * (1.0 - through) * push.color * here;
    left *= through;
  }
  outColor = vec4(light, 1.0 - left);
}
