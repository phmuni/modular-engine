#pragma once
// The engine's way to the GPU, over Vulkan 1.3; nothing above this folder includes Vulkan. Main thread only, but for
// preparePipeline's work, which it hands to threads of its own.
//
// How a frame goes: everything recorded between two endFrame() calls is one frame. There is always one open, so a
// texture can be made and filled at any time, before the first frame included.
//
//   gpu::beginPass({{{target}}, {depth}, "opaque"});
//   gpu::setPipeline(gpu::pipeline(desc));
//   gpu::push(constants);                 // up to kMaxPush bytes: usually addresses of buffers and texture numbers
//   gpu::draw(3);
//   gpu::endPass();
//
// Four rules keep the layer small:
//   * Shaders get everything by number or address. Every texture is in one table, buffers are read through their
//     address, and vertices are fetched by the vertex shader, so there is nothing to bind but the indices.
//   * Outside a pass every texture can be read. A pass takes its targets for itself and gives them back as it ends, so
//     no caller ever writes a barrier. A pass must not read what it draws into, and only fragment and compute shaders
//     read what a pass has drawn: a vertex shader that did would hold up every pass before it.
//   * Uploads happen before everything else the frame does, whenever they are asked for.
//   * The memory of a frame (allocate) and what is destroyed wait for the GPU by themselves.
//
// Rows go up, as the engine's shaders and textures have them: the first row of a target is the bottom of the picture.
// The window's own rows go down, and a pass into screen() turns the picture over.

#include "gpu/types.h"
#include <cstring>
#include <string>
#include <type_traits>

struct SDL_Window;

namespace gpu {

constexpr size_t kMaxPush = 128;         // what every Vulkan 1.3 driver takes
constexpr uint32_t kMaxTextures = 16384; // places in the table

// --- Start and end ---

struct StartOptions {
  SDL_Window *window = nullptr; // made with SDL_WINDOW_VULKAN. Null: no window, frames are drawn into textures only
  glm::ivec2 size{1, 1};        // what screen() measures without one
  bool vsync = true;
  bool validation = false; // Khronos' validation layer, where it is installed: its messages go to the log
};
// False, with the reason in the log and in startError(), when this computer has no driver good enough
bool start(const StartOptions &options);
const std::string &startError();
// Waits for the GPU and frees everything, whatever was not destroyed included
void shutdown();
bool running();

// Why the GPU cannot go on: it stopped answering, or there is no memory left to draw a frame with. From then on nothing
// is sent to it: every call still returns, so that the frame can be ended, and then the program should end too.
enum class Failure { None, Lost, OutOfMemory };
Failure failure();
const char *describe(Failure failure); // for whoever is at the computer
// For the tests: from now on the GPU behaves as if it had failed so
void simulateFailure(Failure failure);

// The Vulkan library the windows must be made for (SDL_Vulkan_LoadLibrary); null: the system's own
const char *libraryPath();

struct Limits {
  std::string device, driver;
  int maxTextureSize = 0;
  int sampleCounts = 1; // the counts of samples a target can have, color and depth together: a bit each (1, 2, 4, 8)
  float maxAnisotropy = 1.0f;
  bool compressedTextures = false; // BC1, BC3 and BC5
  bool halfFloats = false;         // 16-bit arithmetic in shaders (HALF_FLOATS is defined for them)
};
const Limits &limits();

// The samples to ask for: as many as wanted or the next count up of `counts`, else the most there is. Every GPU has 1
// and 4; 2 and 8 not all do.
int samplesFor(int wanted, int counts = limits().sampleCounts);

// Whether the validation layer is checking, and how much it has complained about since the start
bool validating();
int validationMessages();

// --- Frames ---

// Sends the frame and shows it in the window, then starts the next one, waiting when the GPU is two frames behind
void endFrame();
// Sends what was recorded so far and waits until the GPU has done it (reading back does this). Not inside a pass.
void finish();
// A number for the work recorded so far, and whether the GPU has done it
uint64_t recorded();
bool isDone(uint64_t work);

void setVsync(bool enabled);
// Off: frames are drawn but not shown, so they do not wait for the display either (benchmarks)
void setPresenting(bool enabled);
// The image this frame shows, at the window's size in pixels. Without a window or while not presenting, a texture of
// the same format.
Texture screen();
glm::ivec2 screenSize();

// --- Textures ---

// None, with the reason in the log, when the GPU cannot have it. A target starts black (depth: at 1); any other has to
// be filled before it is read.
Texture createTexture(const TextureDesc &desc);
void destroy(Texture &texture); // and makes it none (this, as every destroy(), may come after shutdown())
const TextureDesc &descOf(Texture texture);
// The rows from `y` on of a level; `layer` as in Target (Volume: the slice). Seen by everything drawn this frame.
void upload(Texture texture, const void *data, size_t bytes, int level = 0, int layer = 0, int y = 0, int rows = 0);
// Fills levels 1 and up from level 0
void generateMipmaps(Texture texture);
// Shaders see levels from this one on; for a texture whose larger ones are still to come
void setFirstLevel(Texture texture, int level);
// A level of one's first layer over `layer` of the other, stretched to its size
void copy(Texture from, Texture to, Filter filter = Filter::Nearest, int layer = 0, int fromLevel = 0);
// Waits for the GPU. The pixels of a level in the texture's own format, rows packed tight.
std::vector<uint8_t> read(Texture texture, int level = 0, int layer = 0);
// The same in two steps, to do without the wait: the second does not have to once isDone(reading.work)
Reading startReading(Texture texture, int level = 0, int layer = 0);
std::vector<uint8_t> finishReading(Reading &reading); // and lets go of it

// --- Memory ---

// Shaders read it; filled now or through upload()
Buffer createBuffer(size_t bytes, const void *data = nullptr, const char *name = "");
void destroy(Buffer &buffer);
void upload(Buffer buffer, const void *data, size_t bytes, size_t offset = 0);
uint64_t address(Buffer buffer);
std::vector<uint8_t> read(Buffer buffer, size_t bytes, size_t offset = 0); // waits for the GPU
// Always gives memory to write into: when the GPU has none left, failure() says so and the frame is not drawn
Slice allocate(size_t bytes, size_t alignment = 16);
template <typename T> Slice allocate(const T *items, size_t count) {
  static_assert(std::is_trivially_copyable_v<T>);
  Slice slice = allocate(sizeof(T) * count);
  if (count > 0)
    std::memcpy(slice.data, items, sizeof(T) * count);
  return slice;
}
// One value, for shaders to read at the address this gives
template <typename T> uint64_t allocateValue(const T &value) { return allocate(&value, 1).address; }

// --- Shaders and pipelines ---

// From SPIR-V (shaderCompiler.h). Destroying one is fine while its pipelines are drawn with.
Shader createShader(Stage stage, const std::vector<uint32_t> &spirv, const char *name = "");
void destroy(Shader &shader);
// The pipeline for a description: made the first time it is asked for, which can take a tenth of a second
Pipeline pipeline(const PipelineDesc &desc);
Pipeline computePipeline(Shader shader);
// Make it on another thread, for pipeline() and computePipeline() to find
void preparePipeline(const PipelineDesc &desc);
void prepareComputePipeline(Shader shader);
bool isReady(const PipelineDesc &desc);
size_t pipelinesWaiting();
// How many pipeline() has made itself so far, holding the frame back: each is one that preparePipeline() was not told
// of
size_t pipelinesUnprepared();
// Where the driver's compiled pipelines are kept between runs; set before start(), empty for nowhere. The driver never
// lets go of those of shaders that changed since: past `maxBytes` the file goes, and the next run starts it over.
void setPipelineCachePath(const std::string &path, size_t maxBytes = 64 * 1024 * 1024);

// --- Drawing ---

void beginPass(const PassDesc &pass);
void endPass();
bool inPass();
PipelineDesc passFormats(); // a description with the formats and samples of the open pass, to add the shaders to
// A new pass starts with the whole target, back faces culled (counterclockwise is the front), and the depth test on
// (less or equal) and writing when it has a depth
void setViewport(int x, int y, int width, int height);
void setScissor(int x, int y, int width, int height);
void setCulling(bool enabled);
void setDepth(Compare compare, bool write);
void setDepthBias(float constant, float slope); // 0 and 0: none
void setPipeline(Pipeline pipeline);
void push(const void *data, size_t bytes);
template <typename T> void push(const T &constants) {
  static_assert(sizeof(T) <= kMaxPush && std::is_trivially_copyable_v<T>);
  push(&constants, sizeof(T));
}
void bindIndices(Buffer buffer, bool wide = true); // wide: 32-bit indices, else 16
void bindIndices(const Slice &slice, bool wide = true);
void draw(uint32_t vertices, uint32_t instances = 1, uint32_t firstVertex = 0, uint32_t firstInstance = 0);
void drawIndexed(uint32_t indices, uint32_t instances = 1, uint32_t firstIndex = 0, int32_t vertexOffset = 0,
                 uint32_t firstInstance = 0);
void drawIndexed(const Slice &commands, uint32_t count); // DrawCommands

// Compute, outside a pass. What it writes can be read by everything after it.
void dispatch(Pipeline pipeline, const void *constants, size_t bytes, glm::uvec3 groups,
              const std::vector<Texture> &writes = {});
template <typename T>
void dispatch(Pipeline pipeline, const T &constants, glm::uvec3 groups, const std::vector<Texture> &writes = {}) {
  static_assert(sizeof(T) <= kMaxPush && std::is_trivially_copyable_v<T>);
  dispatch(pipeline, &constants, sizeof(T), groups, writes);
}

// --- Timing and captures ---

// Marks a moment of the GPU's work, outside a pass; 0 when the frame has no more marks to give or the GPU no clock.
// With nothing recorded since the last mark it is that one: each costs time of its own (KosmicKrisp: close to 0.1 ms).
uint32_t markTime();
// Between two marks: known two frames later, or after finish(). Below 0 while it is not, or when it is no longer kept.
double millisecondsBetween(uint32_t first, uint32_t second);
void beginLabel(const char *name); // shows in captures
void endLabel();

} // namespace gpu
