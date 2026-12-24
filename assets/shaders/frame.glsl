// What a pass gives everything it draws. The structures are the ones of src/rendering/shaderTypes.h, field by field.

// Worked out once a frame from a Light: its color already linear and scaled, its cone as a slope
struct LightData {
  vec3 position;
  float inverseRange; // 1 / the distance where it ends
  vec3 radiance;      // color * intensity * PI: albedo / PI then gives albedo * color * intensity * NdotL
  vec3 toLight; // directional and spot: from what is lit back toward it, along its axis
  float coneScale, coneOffset; // spot: clamp(cosine * scale + offset, 0, 1), others: 0 and 1
  float shadowFar;             // the far plane of its shadow's cube map
  int shadowSlot;              // -1: none
  int bakedShadow;             // which lightmap * 4 + the channel its baked shadow is in, -1: none
};

// What every pixel in reach of a point or spot light reads of it. The less that is the better: most of what a light
// costs is reading it.
struct LampData {
  vec4 place;    // the position, and in w 1 / the distance where it ends
  vec4 radiance; // rgb the light's
};

struct CascadeData {
  mat4 matrix;
  float end;   // how far from the camera it reaches, along the view
  float texel; // of its map, in the world
};

// A sky as the light from everywhere (see ibl.h)
struct SkyLightData {
  int mode; // 0 none, 1 one color, 2 the cube maps
  Texture irradiance;
  Texture reflections;
  vec2 turn; // cosine and sine of its rotation around +Y
  vec3 color;
};

// A baked cubemap (see cubemaps.h)
struct ProbeData {
  vec3 center;
  float blend; // it fades in over this distance from the edges of its box
  vec3 low;
  float intensity;
  vec3 high;
  Texture reflections;
  vec3 irradiance[9]; // spherical harmonics
  int followsBox; // 1: reflections come from the walls of the box
};

// A grid of baked light probes (see lightProbes.h)
struct LightVolumeData {
  vec3 low;
  float blend;
  vec3 high;
  float intensity;
  vec3 points; // along each axis
  Texture light; // a block of the points for each color channel, then one for each flicker, stacked along z
  vec4 flickers[4]; // the lights in it that flicker: color * brightness now, w 1 where there is one
};

// A lightmap (see lightmaps.h)
struct LightmapData {
  Texture texture; // an array: a few layers for each page
  float intensity;
  int firstFlicker;      // in lightFlickers
  int firstFlickerLayer; // of a page's layers, and how many
  int flickerLayers;
};

layout(buffer_reference, scalar) readonly buffer LightList { LightData at[]; };
layout(buffer_reference, scalar) buffer LampList { readonly LampData at[]; }; // (so that a function can be given one)
layout(buffer_reference, scalar) readonly buffer ClusterList { uvec2 at[]; }; // where its lights begin, and how many
layout(buffer_reference, scalar) readonly buffer IndexList { uint at[]; };    // of the clusters' lights
layout(buffer_reference, scalar) readonly buffer ProbeList { ProbeData at[]; };
layout(buffer_reference, scalar) readonly buffer JointList { mat3x4 at[]; }; // the rows of an affine matrix

const int FOG_LINEAR = 1, FOG_EXPONENTIAL = 2;
struct FogData {
  vec3 color; // linear
  int mode;   // 0: none
  float start, end, density;
};

// How much of what is `dist` away is seen through the fog
float throughFog(FogData fog, float dist) {
  if (fog.mode == FOG_LINEAR)
    return 1.0 - clamp((dist - fog.start) / (fog.end - fog.start), 0.0, 1.0);
  return fog.mode == FOG_EXPONENTIAL ? exp(-dist * dist * fog.density * fog.density) : 1.0;
}

// Volumetric fog (see volumetricFog.h): it thins out above a height
struct AirData {
  float density; // 0: none
  float height;  // where it starts to thin
  float falloff; // how fast
  float reach;   // how far from the camera it goes
};

float airDensity(AirData air, float y) { return air.density * exp(-air.falloff * max(y - air.height, 0.0)); }

// How much of what is at `at` is seen from `eye` through the air
float throughAir(AirData air, vec3 eye, vec3 at) {
  if (air.density <= 0.0)
    return 1.0;
  vec3 path = at - eye;
  path *= min(1.0, air.reach / max(length(path), 1e-4));
  float density = 0.0;
  for (int i = 0; i < 8; ++i)
    density += airDensity(air, eye.y + path.y * (float(i) + 0.5) / 8.0);
  return exp(-length(path) * density / 8.0);
}

struct FrameData {
  mat4 view;
  mat4 projection;
  mat4 viewProjection;
  vec3 eye;
  float time; // seconds of game time
  vec3 forward;
  int gammaCorrect;
  vec2 pixel; // 1 / the size of what is drawn into

  // Lights (see clusteredLights.h)
  LightList directionalLights;
  LampList lamps;        // the point and spot lights
  LightList lampDetails; // the same ones
  ClusterList clusters;
  IndexList clusterLamps; // their numbers, and what they have (LAMP_HAS_CONE, LAMP_HAS_SHADOW)
  JointList joints;
  ProbeList probes;
  int directionalCount;
  float plainAmbient; // how much of the light is the plain one of a scene without lights (an area may fade its sun in)
  int showLightCounts; // the light heat map
  vec2 clusterTiles;  // tiles per pixel
  vec2 clusterSlices; // log2(depth) * x + y is the slice

  // Shadows
  CascadeData cascades[SHADOW_CASCADES];
  Texture sunShadows; // read when sunHasShadow
  Texture pointShadows; // read for the lights that have a slot in it
  int sunHasShadow;
  float pointShadowTexel; // of a cube's face at distance 1

  // The light from around
  vec3 ambient;
  float skyBlend; // from the first sky to the second
  SkyLightData skies[2];
  Texture brdf;
  float lastReflectionLevel; // of the cube maps: roughness 1
  int lightVolumeCount;
  LightVolumeData volumes[MAX_LIGHT_VOLUMES];
  LightmapData lightmaps[MAX_LIGHTMAPS];
  float lightFlickers[MAX_LIGHT_FLICKERS];

  FogData fog;
  AirData air;

  // What the screen has before this pass
  Texture ambientOcclusion; // none: unoccluded
  Texture reflections;      // none: no screen-space ones
  Texture opaqueColor;      // for transparent surfaces: what is behind them; none: nothing reflects or refracts it
  Texture opaqueDepth;
  float textureBias; // below 0 for sharper textures, which the temporal antialiasing smooths

  // Screen-space reflections of transparent surfaces (see ssr.h)
  float reflectionReach;
  float reflectionThickness;
  float reflectionRoughest; // what is rougher has none
  float reflectionIntensity;
  float near;
};
layout(buffer_reference, scalar) readonly buffer Frame { FrameData data; };

// Colors are authored in sRGB; with gamma correction lighting is computed on linear values, which keeps midtones and
// the falloff of lights from looking too dark
vec3 toLinear(int gammaCorrect, vec3 color) { return gammaCorrect == 1 ? pow(color, vec3(2.2)) : color; }
