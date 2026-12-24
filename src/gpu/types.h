#pragma once
// What the GPU layer (gpu.h) is told and gives back, without any Vulkan: handles, formats and descriptions.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <vector>

namespace gpu {

// A texture, by its place in the one table every shader reads (textures.glsl): the number goes into a buffer or a push
// constant as it is. 0 is none; a shader that reads it anyway as a flat texture gets white, and must not
// read it as any other kind.
struct Texture {
  uint32_t id = 0;
  explicit operator bool() const { return id != 0; }
  bool operator==(Texture other) const { return id == other.id; }
  bool operator!=(Texture other) const { return id != other.id; }
  bool operator<(Texture other) const { return id < other.id; }
};

// Memory that lives until it is destroyed. Shaders read it by its address (gpu::address).
struct Buffer {
  uint32_t id = 0;
  explicit operator bool() const { return id != 0; }
  bool operator==(Buffer other) const { return id == other.id; }
};

struct Shader {
  uint32_t id = 0;
  explicit operator bool() const { return id != 0; }
  bool operator==(Shader other) const { return id == other.id; }
};

struct Pipeline {
  uint32_t id = 0;
  explicit operator bool() const { return id != 0; }
};

// A piece of this frame's memory, written by the CPU and gone when the GPU is done with the frame (gpu::allocate)
struct Slice {
  void *data = nullptr;
  uint64_t address = 0; // what shaders read it by
  Buffer buffer;        // the block it is in, for the calls that take a buffer (indices, indirect draws)
  size_t offset = 0;
};

// Pixels on their way back to the CPU (gpu::startReading)
struct Reading {
  Buffer buffer;
  size_t bytes = 0;
  uint64_t work = 0;
  bool blueFirst = false;
  explicit operator bool() const { return static_cast<bool>(buffer); }
};

enum class Format : uint8_t {
  None,
  R8,
  RG8,
  RGBA8,
  R16,
  RG16F,
  RGBA16F,
  RG11B10F, // three small floats with no sign: HDR color in half the memory
  R32F,
  RGBA32F,
  BC1,   // opaque color
  BC3,   // color and alpha
  BC5,   // two channels: normal maps
  Depth, // 32-bit float, 0 near and 1 far
  Screen // whatever the window's images are
};

enum class TextureKind : uint8_t { Flat, Array, Cube, CubeArray, Volume };
enum class Filter : uint8_t { Nearest, Linear };
enum class Wrap : uint8_t { Repeat, Clamp, White }; // White: past the edge reads 1 (a shadow map's far plane)

// How a texture is read; part of the texture, as each is read one way
struct Sampling {
  Filter filter = Filter::Linear;
  Filter mipmaps = Filter::Linear;
  Wrap wrap = Wrap::Repeat;
  bool compare = false; // a shadow sampler: gives how much of the depth is at or past the one asked about
  float anisotropy = 1.0f;
};

struct TextureDesc {
  TextureKind kind = TextureKind::Flat;
  Format format = Format::RGBA8;
  int width = 1, height = 1;
  int layers = 1; // Array: its layers; CubeArray: its cubes; Volume: its depth
  int levels = 1;
  int samples = 1;
  bool target = false;  // passes draw into it
  bool storage = false; // compute shaders write it: the first layer, or the whole of a volume
  Sampling sampling;
  const char *name = ""; // for error messages and captures
};

// Bytes of a level of a format, rows packed tight (whole 4x4 blocks for BC)
size_t bytesOf(Format format, int width, int height);
bool isCompressed(Format format);
bool isDepth(Format format);
bool isWritable(Format format); // by a compute shader, on this GPU (TextureDesc::storage)

enum class Load : uint8_t { Keep, Clear, Discard }; // Discard: every pixel is about to be drawn over

// One face of what a pass draws into
struct Target {
  Texture texture;
  int layer = 0; // Cube and CubeArray: cube * 6 + face
  int level = 0;
  Load load = Load::Clear;
  glm::vec4 clear{0.0f};
  bool store = true; // false: only this pass needs it (a multisampled target that is resolved)
  Texture resolve;   // where the samples are averaged as the pass ends (depth: the first sample)
  int resolveLayer = 0;
};

struct PassDesc {
  std::vector<Target> colors;
  Target depth; // clear.x is the depth
  const char *name = "";
};

// Off: the color is not written at all
enum class Blend : uint8_t { None, Alpha, Add, Premultiplied, Multiply, Off };
enum class Compare : uint8_t { Always, Less, LessEqual, Equal, Never };
enum class Topology : uint8_t { Triangles, TriangleStrip, Lines };

constexpr size_t kMaxColors = 4; // a pass draws into at once

// What a pipeline is made for. Culling, the depth test and its bias are not here: they are set while drawing.
struct PipelineDesc {
  Shader vertex, fragment;
  std::array<Format, kMaxColors> colors{}; // up to the first None
  std::array<Blend, kMaxColors> blends{};
  Format depth = Format::None;
  int samples = 1;
  Topology topology = Topology::Triangles;
  bool alphaToCoverage = false;
  bool operator==(const PipelineDesc &other) const;
};

enum class Stage : uint8_t { Vertex, Fragment, Compute };

// One vkCmdDrawIndexedIndirect command, as the GPU reads it
struct DrawCommand {
  uint32_t indexCount = 0, instanceCount = 1, firstIndex = 0;
  int32_t vertexOffset = 0;
  uint32_t firstInstance = 0;
};

} // namespace gpu

template <> struct std::hash<gpu::Texture> {
  size_t operator()(gpu::Texture texture) const noexcept { return std::hash<uint32_t>{}(texture.id); }
};
