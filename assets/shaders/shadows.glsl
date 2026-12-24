// How much of a light the static scene and the casters hide

// The lightmap under this pixel, read once
struct Lightmap {
  int index; // which one, -1: none
  float layer;
  vec2 uv;
  vec4 light;     // rgb the light, a mask channel 0
  vec4 direction; // rgb where it comes from, a mask channel 1
};

vec4 lightmapAt(Texture pages, vec3 at) { return textureLod(textures2DArray[nonuniformEXT(pages.id)], at, 0.0); }

Lightmap noLightmap() { return Lightmap(-1, 0.0, vec2(0.0), vec4(0.0), vec4(0.0)); }

Lightmap readLightmap(float code, vec2 uv) {
  Lightmap map = noLightmap();
  if (code < 0.0)
    return map;
  const int whole = int(code + 0.5);
  map.index = whole / 4096;
  map.layer = float(whole - map.index * 4096);
  map.uv = uv;
  const LightmapData info = frame.lightmaps[map.index];
  map.light = lightmapAt(info.texture, vec3(uv, map.layer));
  map.direction = lightmapAt(info.texture, vec3(uv, map.layer + 1.0));
  for (int k = 0; k < info.flickerLayers; ++k) {
    const float at = map.layer + float(info.firstFlickerLayer + k);
    // Which light it is cannot be blended between texels
    const ivec2 size = textureSize(textures2DArray[nonuniformEXT(info.texture.id)], 0).xy;
    const ivec2 texel = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
    const float number = texelFetch(textures2DArray[nonuniformEXT(info.texture.id)], ivec3(texel, int(at)), 0).a;
    const int light = int(clamp(number, 0.0, float(MAX_LIGHT_FLICKERS)) + 0.5);
    if (light > 0)
      map.light.rgb += lightmapAt(info.texture, vec3(uv, at)).rgb *
                       frame.lightFlickers[min(light - 1 + info.firstFlicker, MAX_LIGHT_FLICKERS - 1)];
  }
  return map;
}

// How much of a light the static scene hides, as it was baked: 0 when that is not known
float bakedShadow(int mask, Lightmap map) {
  if (mask < 0 || mask / 4 != map.index)
    return 0.0;
  const int channel = mask & 3;
  if (channel == 0)
    return 1.0 - map.light.a;
  if (channel == 1)
    return 1.0 - map.direction.a;
  return 1.0 - lightmapAt(frame.lightmaps[map.index].texture, vec3(map.uv, map.layer + 2.0))[channel - 2];
}

const float kBias = 0.0005; // so that a surface does not shade itself

// Lit from 0 to 1 at a place in a cascade's map; outside of it, and past its far end, it is lit
float cascadeLit(int cascade, vec3 place) {
  return place.z > 1.0 ? 1.0
                       : texture(sampler2DArrayShadowOf(frame.sunShadows),
                                 vec4(place.xy, float(cascade), place.z - kBias));
}

vec3 cascadePlace(int cascade, vec3 at) {
  const vec3 place = (frame.cascades[cascade].matrix * vec4(at, 1.0)).xyz;
  return vec3(place.xy * 0.5 + 0.5, place.z);
}

float cascadeShadow(int cascade, vec3 at, vec3 normal) {
  // Off the surface by a couple of texels, against acne; they grow from cascade to cascade, and so does this
  const vec3 place = cascadePlace(cascade, at + normal * frame.cascades[cascade].texel * 1.5);
  if (place.z > 1.0)
    return 0.0;
  // 3x3 taps, each a filtered 2x2 comparison. Written out: in a loop each would wait for the one before it
  const float off = 1.5 / float(SHADOW_CASCADE_SIZE);
#define TAP(x, y)                                                                                                      \
  texture(sampler2DArrayShadowOf(frame.sunShadows),                                                                    \
          vec4(place.xy + vec2(x, y) * off, float(cascade), place.z - kBias))
  const float lit = TAP(-1, -1) + TAP(-1, 0) + TAP(-1, 1) + TAP(0, -1) + TAP(0, 0) + TAP(0, 1) + TAP(1, -1) +
                    TAP(1, 0) + TAP(1, 1);
#undef TAP
  return 1.0 - lit / 9.0;
}

// `reach`: how much the sun's shadow has to say here, 1 near the camera and 0 past its distance or without one
float sunShadow(vec3 at, vec3 normal, out float reach) {
  reach = 0.0;
  if (frame.sunHasShadow == 0)
    return 0.0;
  const float depth = dot(at - frame.eye, frame.forward);
  int cascade = 0;
  while (cascade < SHADOW_CASCADES && depth >= frame.cascades[cascade].end)
    ++cascade;
  if (cascade == SHADOW_CASCADES)
    return 0.0;

  reach = 1.0;
  const float shadow = cascadeShadow(cascade, at, normal), end = frame.cascades[cascade].end;
  if (cascade + 1 < SHADOW_CASCADES) {
    // The end of each blends into the next one, which is blurrier, instead of changing in a line
    const float from = mix(end, cascade > 0 ? frame.cascades[cascade - 1].end : 0.0, SHADOW_CASCADE_BLEND);
    const float next = (depth - from) / (end - from);
    return next > 0.0 ? mix(shadow, cascadeShadow(cascade + 1, at, normal), next) : shadow;
  }
  reach = 1.0 - smoothstep(end * 0.6, end, depth); // fades out instead of ending in a line
  return shadow * reach;
}

// The depth the face of a cube map toward `ray` has for its end: along the face's axis, as a projection stores it
float cubeFaceDepth(vec3 ray, float far) {
  const vec3 a = abs(ray);
  const float z = max(a.x, max(a.y, a.z));
  return far / (far - POINT_SHADOW_NEAR) * (1.0 - POINT_SHADOW_NEAR / z);
}

float pointLit(LightData light, vec3 ray) {
  return textureLod(samplerCubeArrayShadowOf(frame.pointShadows), vec4(ray, float(light.shadowSlot)),
                    cubeFaceDepth(ray, light.shadowFar), 0.0);
}

float pointShadow(LightData light, vec3 at, vec3 normal, float dist, Lightmap map) {
  if (light.shadowSlot < 0 || dist >= light.shadowFar)
    return bakedShadow(light.bakedShadow, map);
  // Off the surface by about two texels at this distance, against acne
  const float texel = frame.pointShadowTexel * dist;
  const vec3 ray = at + normal * texel * 2.0 - light.position;
  // 5 taps across the face, each a filtered 2x2 comparison
  const vec3 axis = abs(ray.y) < 0.99 * length(ray) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
  const vec3 side = normalize(cross(ray, axis)) * texel * 1.5;
  const vec3 up = normalize(cross(ray, side)) * texel * 1.5;
  return 1.0 - (pointLit(light, ray) + pointLit(light, ray + side) + pointLit(light, ray - side) +
                pointLit(light, ray + up) + pointLit(light, ray - up)) / 5.0;
}
