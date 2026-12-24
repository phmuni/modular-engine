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
  ClusterList tiles;   // of the screen, as wide as a cluster: the lamps that reach any of what is seen there
  IndexList tileLamps; // their numbers, as in frame.clusterLamps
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
vec4 turned(vec4 cosine) {
  const float g = push.forward;
  const vec4 x = max(1.0 + g * g - 2.0 * g * cosine, vec4(1e-4));
  return (1.0 - g * g) / (x * sqrt(x));
}
float turned(float cosine) { return turned(vec4(cosine)).x; }

// What a directional light gives the air along the ray, where nothing is in its way
vec3 sunLight(LightData sun, vec3 ray) { return sun.radiance / (4.0 * PI) * turned(dot(ray, sun.toLight)); }

// The steps the ray is walked in, nearest first, in groups of four: how far along it each looks, and how much of the
// light that is turned there gets to the camera (0 past the last one). What is read for a group goes out together:
// one by one each would wait for the one before it.
struct Steps {
  int groups;
  vec4 at[MAX_FOG_STEPS / 4];
  vec4 share[MAX_FOG_STEPS / 4];
};
Steps steps;

// How much of the steps' share the sun's shadow takes. `perDepth`: along the ray, for a unit of depth
float sunShaded(vec3 ray, float perDepth) {
  float shaded = 0.0;
  const float last = frame.cascades[SHADOW_CASCADES - 1].end * perDepth; // it is lit past there
  const vec2 ends = vec2(frame.cascades[0].end, frame.cascades[1].end) * perDepth; // (there are three)
  for (int i = 0; i < steps.groups && steps.at[i].x < last; ++i) {
    vec4 lit, z;
#define LOOK(k)                                                                                                        \
  {                                                                                                                    \
    const float at = steps.at[i][k];                                                                                   \
    const int cascade = at < ends.x ? 0 : at < ends.y ? 1 : 2;                                                         \
    const vec3 place = cascadePlace(cascade, frame.eye + ray * at);                                                    \
    z[k] = place.z;                                                                                                    \
    lit[k] = textureLod(sampler2DArrayShadowOf(frame.sunShadows),                                                      \
                        vec4(place.xy, float(cascade), place.z - kBias), 0.0);                                         \
  }
    LOOK(0) LOOK(1) LOOK(2) LOOK(3)
#undef LOOK
    // Past the far side of the map, and past the last one, it is lit
    const vec4 counts = vec4(lessThanEqual(z, vec4(1.0))) * vec4(lessThan(steps.at[i], vec4(last)));
    shaded += dot((1.0 - lit) * counts, steps.share[i]);
  }
  return shaded;
}

// The light of the lamps around the ray that turns toward the camera. A lamp at a time, over the steps in its reach:
// most of what a lamp costs is reading it, and its distance to a ray is all there is to know of most steps.
vec3 lampsLight(vec3 ray, float end) {
  vec3 sum = vec3(0.0);
  const ivec2 tile = min(ivec2(gl_FragCoord.xy * 2.0 * frame.clusterTiles), ivec2(CLUSTER_GRID_X, CLUSTER_GRID_Y) - 1);
  const uvec2 around = push.tiles.at[tile.y * CLUSTER_GRID_X + tile.x];
  for (uint k = around.x; k < around.x + around.y; ++k) {
    const uint lamp = push.tileLamps.at[k];
    const LampData data = frame.lamps.at[lamp & LAMP_NUMBER];
    const vec3 toLamp = data.place.xyz - frame.eye;
    const float nearest = dot(toLamp, ray); // where along the ray it is
    const vec3 aside = toLamp - ray * nearest;
    const float aside2 = dot(aside, aside), inside2 = 1.0 / (data.place.w * data.place.w) - aside2;
    if (inside2 <= 0.0)
      continue;
    const float inside = sqrt(inside2), from = nearest - inside, to = nearest + inside;
    if (to <= 0.0 || from >= end)
      continue;
    LightData light;
    const bool cone = (lamp & LAMP_HAS_CONE) != 0u;
    bool shadow = (lamp & LAMP_HAS_SHADOW) != 0u;
    if (cone || shadow)
      light = frame.lampDetails.at[lamp & LAMP_NUMBER];
    shadow = shadow && light.shadowSlot >= 0;

    float found = 0.0;
    const float reach2 = data.place.w * data.place.w;
    const float axisAt = cone ? dot(toLamp, light.toLight) : 0.0, axisAlong = cone ? dot(ray, light.toLight) : 0.0;
    // A step ends at (its number / how many)^1.5 of the way (main): the first that may be in reach
    const int first = max(int(pow(max(from, 0.0) / end, 2.0 / 3.0) * float(push.steps)) - 1, 0);
    for (int i = first / 4; i < steps.groups && steps.at[i].x < to; ++i) {
      const vec4 at = steps.at[i], along = nearest - at, square = along * along + aside2;
      const vec4 inverse = inversesqrt(max(square, vec4(1e-8)));
      vec4 left = steps.share[i] * vec4(lampFalloff(half4(min(square * reach2, 1.0))));
      if (cone)
        left *= clamp((axisAt - at * axisAlong) * inverse * light.coneScale + light.coneOffset, 0.0, 1.0);
      if (left == vec4(0.0))
        continue;
      if (shadow) {
        const vec4 lit = vec4(pointLit(light, ray * at.x - toLamp), pointLit(light, ray * at.y - toLamp),
                              pointLit(light, ray * at.z - toLamp), pointLit(light, ray * at.w - toLamp));
        left *= mix(vec4(1.0), lit, lessThan(square, vec4(light.shadowFar * light.shadowFar)));
      }
      found += dot(left, turned(along * inverse));
    }
    sum += data.radiance.rgb / (4.0 * PI) * found;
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

  float left = 1.0, to = 0.0, share = 0.0;
  int count = 0;
  for (steps.groups = 0; count < push.steps && left >= 0.005; ++steps.groups) {
    vec4 at, shares;
    for (int k = 0; k < 4; ++k, ++count) {
      // Short steps near the camera, longer ones away
      const float from = to, part = float(count + 1) / float(push.steps);
      to = part * sqrt(part) * end;
      at[k] = mix(from, to, start);
      const float density = airDensity(frame.air, frame.eye.y + ray.y * at[k]);
      // What is lit along the step and gets through the rest of it
      const float through = density < 1e-6 || left < 0.005 ? 1.0 : exp(-density * (to - from));
      shares[k] = left * (1.0 - through);
      left *= through;
    }
    steps.at[steps.groups] = at;
    steps.share[steps.groups] = shares;
    share += dot(shares, vec4(1.0));
  }

  vec3 light = everywhere * share;
  if (frame.directionalCount > 0)
    light += sun * (frame.sunHasShadow == 1 ? share - sunShaded(ray, perDepth) : share);
  light += lampsLight(ray, end);
  outColor = vec4(light * push.color, 1.0 - left);
}
