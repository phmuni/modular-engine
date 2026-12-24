#pragma once
// What the files of src/gpu share: the device, the frame being recorded and what the handles stand for. Internal: the
// only header that includes Vulkan.

#include "gpu/gpu.h"
#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vk_mem_alloc.h>
#include <volk.h>

namespace gpu {

constexpr int kFramesInFlight = 2;
constexpr uint32_t kMarksPerFrame = 256;

// A frame's memory comes from blocks this large; what does not fit in one gets a block of its own
constexpr size_t kBlockSize = 4u * 1024u * 1024u;
constexpr size_t kBlockAlignment = 256;

struct TextureEntry {
  TextureDesc desc;
  std::string name;
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkImage image = VK_NULL_HANDLE;
  VmaAllocation memory = VK_NULL_HANDLE; // null for the window's images, which are the swapchain's
  VkImageView view = VK_NULL_HANDLE;     // what shaders read
  VkImageLayout rest = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; // the layout it is in outside passes
  std::unordered_map<uint32_t, VkImageView> targetViews;         // by layer and level, made as passes ask for them
  int firstLevel = 0;
  bool rowsDown = false; // its first row is the top of the picture, as the window has it
};

struct BufferEntry {
  std::string name;
  VkBuffer buffer = VK_NULL_HANDLE;
  VmaAllocation memory = VK_NULL_HANDLE;
  uint8_t *data = nullptr; // where the CPU sees it, if it does
  VkDeviceAddress address = 0;
  size_t size = 0;
};

// Things by number, from 1; a number is used again only once `free` is called
template <typename T> class Table {
public:
  uint32_t add(T item) {
    if (!m_free.empty()) {
      const uint32_t id = m_free.back();
      m_free.pop_back();
      m_items[id] = std::move(item);
      m_used[id] = true;
      return id;
    }
    m_items.push_back(std::move(item));
    m_used.push_back(true);
    return static_cast<uint32_t>(m_items.size() - 1);
  }
  T *find(uint32_t id) { return id < m_items.size() && m_used[id] ? &m_items[id] : nullptr; }
  void hide(uint32_t id) { m_used[id] = false; } // no longer found, and its number not used again yet
  void free(uint32_t id) { m_free.push_back(id); }
  uint32_t end() const { return static_cast<uint32_t>(m_items.size()); }
  size_t freeCount() const { return m_free.size(); }

private:
  std::deque<T> m_items = std::deque<T>(1); // a deque: adding one does not move the others
  std::vector<bool> m_used = {false};
  std::vector<uint32_t> m_free;
};

// A change to a place of the texture table, for one of the frames' copies of it
struct TableWrite {
  uint32_t place = 0;
  VkImageView view = VK_NULL_HANDLE;
  VkSampler sampler = VK_NULL_HANDLE;
  bool storage = false;
};

// What each frame in flight has of its own
struct Frame {
  VkCommandPool pool = VK_NULL_HANDLE;
  std::vector<VkCommandBuffer> commandBuffers; // all there are, the first `used` of them recorded this frame
  size_t used = 0;
  VkSemaphore acquired = VK_NULL_HANDLE; // the window's image is ready to be drawn into
  VkQueryPool marks = VK_NULL_HANDLE;
  uint32_t firstMark = 0, markCount = 0;
  uint64_t work = 0; // the number of its last submission
  std::vector<Buffer> blocks;
  size_t block = 0, blockUsed = 0;
  std::vector<Buffer> largeBlocks;                  // destroyed when the frame is done
  std::vector<std::unique_ptr<uint8_t[]>> standIns; // what allocate() gives once the GPU has no memory: goes nowhere
  // Its own copy of the texture table: a place is never written while the GPU may be reading it
  VkDescriptorSet table = VK_NULL_HANDLE;
  std::unordered_map<uint32_t, TableWrite> tableWrites; // to make when its turn comes: the last one of each place
};

struct Pass {
  bool active = false;
  bool rowsDown = false;
  bool hasDepth = false;
  bool hasPipeline = false; // the one last set can draw
  glm::ivec2 size{0};
  PipelineDesc formats;
  std::vector<VkImageMemoryBarrier2> after; // gives the targets back
};

struct Context {
  // The device
  VkInstance instance = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  uint32_t queueFamily = 0;
  VkQueue queue = VK_NULL_HANDLE;
  VmaAllocator allocator = VK_NULL_HANDLE;
  float nanosecondsPerTick = 0.0f; // of the GPU's clock; 0: it has none
  bool labels = false;
  Limits limits;

  // What every shader sees: the texture table and the push constants
  VkDescriptorSetLayout tableLayout = VK_NULL_HANDLE;
  VkDescriptorPool tablePool = VK_NULL_HANDLE;
  VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
  std::unordered_map<uint64_t, VkSampler> samplers;
  Table<TextureEntry> textures;
  Table<BufferEntry> buffers;

  // The work: `done` counts up as the GPU finishes submissions
  VkSemaphore done = VK_NULL_HANDLE;
  uint64_t submitted = 0;
  std::array<Frame, kFramesInFlight> frames;
  int frameIndex = 0;
  VkCommandBuffer early = VK_NULL_HANDLE; // uploads: goes before `commands` in each submission
  VkCommandBuffer commands = VK_NULL_HANDLE;
  std::deque<std::pair<uint64_t, std::function<void()>>> deletions; // run once that work is done
  uint32_t nextMark = 1;
  bool workedSinceMark = false;                                            // something was recorded since the last mark
  std::array<std::pair<uint32_t, double>, kMarksPerFrame * 8> markTimes{}; // (mark, ms), a mark at its number's place
  Pass pass;

  // The window
  SDL_Window *window = nullptr;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  VkFormat screenFormat = VK_FORMAT_R8G8B8A8_UNORM;
  VkExtent2D screenExtent{0, 0};
  std::vector<Texture> screenImages;
  std::vector<VkSemaphore> rendered; // one per image: it can be shown
  uint32_t imageIndex = 0;
  bool imageAcquired = false; // this frame has one
  bool waitsForImage = false; // and its first submission is still to wait for it
  bool swapchainOutdated = false;
  bool vsync = true;
  bool presenting = true;
  Failure simulated = Failure::None; // see simulateFailure()
  glm::ivec2 offscreenSize{1, 1};
  Texture offscreen; // in place of the window's image

  Frame &frame() { return frames[frameIndex]; }
};
extern Context *g_context;
inline Context &context() { return *g_context; }

// Logs what failed; true when nothing did
bool check(VkResult result, const char *what);
void setFailure(Failure failure); // the first one stays
void setName(VkObjectType type, uint64_t handle, const std::string &name);
// `action` runs when the GPU is done with everything recorded so far
void whenDone(std::function<void()> action);
void runDeletions(bool all = false);
// False, with an error naming `what`, inside a pass
bool outsidePass(const char *what);

// device.cpp
bool submit(bool present); // false when it was not sent: the GPU has failed
void nextFrame();
void waitFor(uint64_t work);

// memory.cpp
Slice allocateIfAny(size_t bytes, size_t alignment = 16); // allocate(), but none when there is no memory

// textures.cpp
bool startTextures();
void fillPlaceNone(); // what a shader reads for no texture
void stopTextures();
void applyTableWrites(Frame &frame);
VkFormat vulkanFormat(Format format);
VkImageAspectFlags aspectOf(const TextureEntry &entry);
VkImageMemoryBarrier2 barrier(const TextureEntry &entry, VkImageLayout from, VkImageLayout to, int level = 0,
                              int levels = VK_REMAINING_MIP_LEVELS, int layer = 0,
                              int layers = VK_REMAINING_ARRAY_LAYERS);
void recordBarriers(VkCommandBuffer commands, const std::vector<VkImageMemoryBarrier2> &barriers);
VkImageView targetView(TextureEntry &entry, int layer, int level);

// memory.cpp
void stopMemory();
void recycleMemory(Frame &frame);
// Has the GPU copy to where the CPU can read it what `recordCopy` records a copy of (finishReading gives it)
Reading readBack(size_t bytes, const std::function<void(VkBuffer)> &recordCopy);

// swapchain.cpp
bool startSwapchain();
void stopSwapchain();

// pipelines.cpp
bool startPipelines();
void stopPipelines();
VkPipeline handleOf(Pipeline pipeline);

// The stages that read textures; those that read what a pass drew (see the rules in gpu.h)
constexpr VkPipelineStageFlags2 kTransferStages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
constexpr VkPipelineStageFlags2 kReadDrawn =
    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | kTransferStages;
constexpr VkPipelineStageFlags2 kReadAny = kReadDrawn | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
// The window's image is this stage's once it is ready (see submit), so whatever else takes it goes after that
constexpr VkPipelineStageFlags2 kAcquired = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
constexpr VkAccessFlags2 kReadAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;

} // namespace gpu
