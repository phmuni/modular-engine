// What one draw is given: its geometry, instances and material, all by address (shaders::Draw)

struct Vertex {
  vec3 position;
  vec3 normal;
  vec2 uv;
  vec4 tangent; // xyz along +u, w the bitangent's sign
};
struct Skin {
  vec4 joints; // up to four, and how much each weighs
  vec4 weights;
};
struct Instance {
  mat4 model;
  mat3 normal;
  int firstJoint; // of its pose, -1: not skinned
  uint probes;    // up to four of the frame's cubemaps, a byte each, 255: none
  vec4 lightmap;  // its place in the page (offset, scale) and which: lightmap * 4096 + first layer, -1: none
};

const uint HAS_NORMAL_MAP = 1u, DOUBLE_SIDED = 2u, UNLIT = 4u, NO_SCREEN_REFLECTIONS = 8u;

struct MaterialData {
  vec4 baseColor; // times the texture's; authored, as the texture is
  vec3 emission;  // linear, times its strength
  float metallic;
  float roughness;
  float occlusionStrength;
  float heightScale; // 0: no height map
  float refraction;
  uint flags;
  Texture diffuse;
  Texture normal;            // only x and y are read
  Texture emissionMap;
  Texture metallicRoughness; // G roughness, B metallic
  Texture occlusion;
  Texture height;
};

layout(buffer_reference, scalar) readonly buffer Vertices { Vertex at[]; };
layout(buffer_reference, scalar) readonly buffer Skins { Skin at[]; };
layout(buffer_reference, scalar) readonly buffer LightmapUvs { vec2 at[]; };
layout(buffer_reference, scalar) readonly buffer Instances { Instance at[]; };
layout(buffer_reference, scalar) readonly buffer MaterialBuffer { MaterialData data; };

layout(push_constant, scalar) uniform Draw {
  Frame pass;
  Instances instances;
  MaterialBuffer material;
  Vertices vertices;
  Skins skins;
  LightmapUvs lightmapUvs;
  uvec2 extra; // the address of what only its shader has: a surface shader's Params, a terrain, a decal's vertices
  float opacity;
  float alphaCutoff; // of a cut-out: below 0 keeps it all, when its depth is already only of what is there
  int coverage;      // 1: cut-out edges set how much of the pixel's samples they cover
} draw;

#define frame draw.pass.data
