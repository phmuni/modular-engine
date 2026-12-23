// The one table every texture is in (src/gpu/gpu.h). A Texture is its number there: a material or the push constants
// hold it. None (0) reads white as a sampler2D, and must not be read as any other kind.

struct Texture {
  uint id;
};

layout(set = 0, binding = 0) uniform sampler2D textures2D[];
layout(set = 0, binding = 0) uniform sampler2DMS textures2DMS[];
layout(set = 0, binding = 0) uniform sampler2DArray textures2DArray[];
layout(set = 0, binding = 0) uniform sampler2DArrayShadow textures2DArrayShadow[];
layout(set = 0, binding = 0) uniform samplerCube texturesCube[];
layout(set = 0, binding = 0) uniform samplerCubeArray texturesCubeArray[];
layout(set = 0, binding = 0) uniform samplerCubeArrayShadow texturesCubeArrayShadow[];
layout(set = 0, binding = 0) uniform sampler3D textures3D[];

const Texture white = Texture(0u); // what a texture parameter without a picture reads

// As a sampler for GLSL's own functions, for a texture that is the same for the whole draw (a pass' input)
#define sampler2DOf(t) textures2D[(t).id]
#define sampler2DMSOf(t) textures2DMS[(t).id]
#define sampler2DArrayOf(t) textures2DArray[(t).id]
#define sampler2DArrayShadowOf(t) textures2DArrayShadow[(t).id]
#define samplerCubeOf(t) texturesCube[(t).id]
#define samplerCubeArrayOf(t) texturesCubeArray[(t).id]
#define samplerCubeArrayShadowOf(t) texturesCubeArrayShadow[(t).id]
#define sampler3DOf(t) textures3D[(t).id]

// A texture that may differ from one pixel to the next (a material's)
vec4 texture(Texture t, vec2 uv) { return texture(textures2D[nonuniformEXT(t.id)], uv); }
vec4 textureLod(Texture t, vec2 uv, float level) { return textureLod(textures2D[nonuniformEXT(t.id)], uv, level); }
vec4 textureGrad(Texture t, vec2 uv, vec2 dx, vec2 dy) {
  return textureGrad(textures2D[nonuniformEXT(t.id)], uv, dx, dy);
}
ivec2 textureSize(Texture t, int level) { return textureSize(textures2D[nonuniformEXT(t.id)], level); }
