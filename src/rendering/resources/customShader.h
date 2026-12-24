#pragma once
// Custom surface shaders: a small GLSL file with a `surface` and/or `vertex` function that the engine puts into its
// standard lit shader (see parseCustomShader for the file format, and docs/materials.md for what the functions
// receive). This header is the part without the GPU: reading the file, and the values a material gives its parameters.

#include <glm/glm.hpp>
#include <string>
#include <variant>
#include <vector>

enum class ShaderParamType { Float, Vec2, Vec3, Vec4, Texture };

// What a material gives one of its shader's parameters; a texture is an asset path
using ShaderValue = std::variant<float, glm::vec2, glm::vec3, glm::vec4, std::string>;

// A field of the file's `struct Params`
struct ShaderParamDecl {
  std::string name;
  ShaderParamType type = ShaderParamType::Float;
  glm::vec4 defaultValue{0.0f}; // from the file's `defaults`, zero without them (unused for textures)
  size_t offset = 0;            // where the GPU reads it in the struct, in bytes
};

// A custom shader file, read: the code each stage gets and what the editor and materials need to know about it
struct CustomShaderCode {
  std::vector<ShaderParamDecl> params;
  size_t paramsBytes = 0;    // the size of its `struct Params` on the GPU
  std::string vertexStage;   // the file without surface(): the vertex shader includes it
  std::string fragmentStage; // the file without vertex(): the fragment shader includes it
  bool hasSurface = false;
  bool hasVertex = false;
  bool blend = false;            // `#pragma blend`: parts using it are drawn in the transparent pass
  bool cutout = false;           // the fragment stage calls cutBelow(): its draws use alpha-to-coverage when MSAA is on
  bool cutsHoles = false;        // the fragment stage may cut parts away: its depth is not just its triangles'
  bool castsShadow = true;       // false with `#pragma noshadow`: parts using it cast no shadow
  bool screenReflections = true; // false with `#pragma noscreenreflections`: transparent parts skip SSR
  bool usesRefraction =
      false; // surface() references `refraction`, or `#pragma refracts`: needs the opaque copy even with SSR off
  bool refracts = false; // `#pragma refracts`: every pixel of it does, so it needs no blending (see drawTransparent)
  std::string error;     // why the file cannot be used (empty when it can)
};

// The file's text is Vulkan GLSL, with at least one of the two functions; the rest is optional:
//   struct Params {                       // what a material can set: float, vec2, vec3, vec4 and Texture
//       float speed;                      // the functions read it as `params.speed`
//       Texture noiseTexture;
//   };
//   const Params defaults = Params(1.0, white); // what they are until then (0 without it); a texture's is always white
//   void surface(inout Surface s) { }     // after base color and textures, before lighting
//   void vertex(inout VertexData v) { }   // moves the vertex (world space) before projection
//   cutBelow(value, threshold);           // in surface(): cuts the surface away where value < threshold; a discard, or
//                                         // a smooth edge with MSAA (alpha-to-coverage). Prefer it to `discard`.
//   #pragma blend                         // draw with alpha blending (the transparent pass)
//   #pragma noshadow                      // the part casts no shadow (otherwise vertex() and discard show in it)
//   #pragma noscreenreflections           // transparent parts using it do not trace screen-space reflections
//   #pragma refracts                      // every pixel of a transparent part refracts: cheaper to draw with MSAA
// `time` (seconds of game time) is the engine's.
CustomShaderCode parseCustomShader(const std::string &text);

// The value as four numbers, whatever its type (a float fills them all): what a parameter of any type gets from it
glm::vec4 shaderValueAsVec4(const ShaderValue &value);
// Whether the value can be given to a parameter of this type (a number fills a vector; a texture is a path)
bool shaderValueFits(const ShaderValue &value, ShaderParamType type);
// `value` as the declared type: a float given to a vec3 fills it
ShaderValue shaderValueAs(const ShaderValue &value, ShaderParamType type);
// The declaration's default as a value (a texture's: an empty path)
ShaderValue shaderParamDefault(const ShaderParamDecl &decl);
