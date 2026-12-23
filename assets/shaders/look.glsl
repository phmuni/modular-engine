// What a surface is like at a pixel, before light: read from a material (materialLook.glsl), the ground's paint
// (terrainLook.glsl) or the pictures of a far model (impostorLook.glsl)
struct Look {
  vec3 at;     // in the world
  vec3 normal; // with the normal map
  vec3 flatNormal;
  vec2 uv;
  vec3 color; // authored, as the textures are
  float alpha;
  float metallic;
  float roughness;
  float occlusion;
  float refraction;
  vec3 emission; // linear
};
