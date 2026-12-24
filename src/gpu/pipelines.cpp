// Shaders and the pipelines made of them: each made once, on the thread that asks or ahead of time on others

#include "foundation/fileCache.h"
#include "foundation/logger.h"
#include "gpu/context.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

namespace gpu {
namespace {

struct ShaderEntry {
  Stage stage = Stage::Vertex;
  std::string name;
  VkShaderModule module = VK_NULL_HANDLE;
};

enum class State { Waiting, Making, Ready };

struct PipelineEntry {
  PipelineDesc desc; // compute: only `vertex`, the shader
  bool compute = false;
  std::array<ShaderEntry, 2> shaders; // copies: a thread reads them while the main one makes others
  std::vector<VkFormat> formats;
  State state = State::Waiting;
  VkPipeline pipeline = VK_NULL_HANDLE; // null once ready: it could not be made
};

struct DescHash {
  size_t operator()(const PipelineDesc &desc) const {
    size_t hash = desc.vertex.id * 31u + desc.fragment.id;
    const auto add = [&](size_t value) { hash = hash * 1099511628211ull + value; };
    for (Format format : desc.colors)
      add(static_cast<size_t>(format));
    for (Blend blend : desc.blends)
      add(static_cast<size_t>(blend));
    add(static_cast<size_t>(desc.depth));
    add(static_cast<size_t>(desc.samples));
    add(static_cast<size_t>(desc.topology));
    add(desc.alphaToCoverage);
    return hash;
  }
};

std::string g_cachePath;
size_t g_cacheMaxBytes = 0;

struct Pipelines {
  Table<ShaderEntry> shaders;
  Table<PipelineEntry> entries;
  std::unordered_map<PipelineDesc, uint32_t, DescHash> byDesc;
  VkPipelineCache cache = VK_NULL_HANDLE;
  // Under the mutex: the queue, and the state and pipeline of every entry that has been in it
  std::mutex mutex;
  std::condition_variable work, made;
  std::deque<PipelineEntry *> queue;
  size_t making = 0;
  size_t unprepared = 0;
  bool stop = false;
  std::vector<std::thread> threads;
};
Pipelines *g_pipelines = nullptr;

VkPipelineShaderStageCreateInfo stageOf(const ShaderEntry &shader, VkShaderStageFlagBits stage) {
  VkPipelineShaderStageCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
  info.stage = stage;
  info.module = shader.module;
  info.pName = "main";
  return info;
}

VkPipelineColorBlendAttachmentState blendState(Blend blend) {
  VkPipelineColorBlendAttachmentState state{};
  if (blend == Blend::Off)
    return state;
  state.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  if (blend == Blend::None)
    return state;
  state.blendEnable = VK_TRUE;
  state.colorBlendOp = state.alphaBlendOp = VK_BLEND_OP_ADD;
  const auto factors = [&](VkBlendFactor source, VkBlendFactor target, VkBlendFactor sourceAlpha,
                           VkBlendFactor targetAlpha) {
    state.srcColorBlendFactor = source;
    state.dstColorBlendFactor = target;
    state.srcAlphaBlendFactor = sourceAlpha;
    state.dstAlphaBlendFactor = targetAlpha;
  };
  switch (blend) {
  case Blend::Alpha:
    factors(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    break;
  case Blend::Add:
    factors(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE);
    break;
  case Blend::Premultiplied:
    factors(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    break;
  default: // Multiply
    factors(VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE);
    break;
  }
  return state;
}

VkPipeline makeGraphics(const PipelineEntry &entry) {
  const PipelineDesc &desc = entry.desc;
  const std::array<VkPipelineShaderStageCreateInfo, 2> stages{stageOf(entry.shaders[0], VK_SHADER_STAGE_VERTEX_BIT),
                                                              stageOf(entry.shaders[1], VK_SHADER_STAGE_FRAGMENT_BIT)};
  VkPipelineVertexInputStateCreateInfo vertices{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = desc.topology == Topology::Triangles       ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
                      : desc.topology == Topology::TriangleStrip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                                                 : VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  samples.rasterizationSamples = static_cast<VkSampleCountFlagBits>(desc.samples);
  samples.alphaToCoverageEnable = desc.alphaToCoverage;
  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  std::vector<VkPipelineColorBlendAttachmentState> blends;
  for (size_t i = 0; i < entry.formats.size(); ++i)
    blends.push_back(blendState(desc.blends[i]));
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = static_cast<uint32_t>(blends.size());
  blend.pAttachments = blends.data();
  const std::array<VkDynamicState, 9> states{
      VK_DYNAMIC_STATE_VIEWPORT,         VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_CULL_MODE,
      VK_DYNAMIC_STATE_FRONT_FACE,       VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
      VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_DEPTH_BIAS};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = static_cast<uint32_t>(states.size());
  dynamic.pDynamicStates = states.data();
  VkPipelineRenderingCreateInfo targets{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  targets.colorAttachmentCount = static_cast<uint32_t>(entry.formats.size());
  targets.pColorAttachmentFormats = entry.formats.data();
  targets.depthAttachmentFormat = desc.depth == Format::None ? VK_FORMAT_UNDEFINED : VK_FORMAT_D32_SFLOAT;

  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &targets;
  info.stageCount = entry.shaders[1].module ? 2 : 1; // depth alone needs no fragment shader
  info.pStages = stages.data();
  info.pVertexInputState = &vertices;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &samples;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  info.layout = context().pipelineLayout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  check(vkCreateGraphicsPipelines(context().device, g_pipelines->cache, 1, &info, nullptr, &pipeline),
        ("The pipeline of " + entry.shaders[0].name + " and " + entry.shaders[1].name).c_str());
  return pipeline;
}

VkPipeline makeCompute(const PipelineEntry &entry) {
  VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  info.stage = stageOf(entry.shaders[0], VK_SHADER_STAGE_COMPUTE_BIT);
  info.layout = context().pipelineLayout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  check(vkCreateComputePipelines(context().device, g_pipelines->cache, 1, &info, nullptr, &pipeline),
        ("The pipeline of " + entry.shaders[0].name).c_str());
  return pipeline;
}

// Makes `entry`, which the caller has marked as Making. `lock` is let go of meanwhile.
void make(PipelineEntry &entry, std::unique_lock<std::mutex> &lock) {
  ++g_pipelines->making;
  lock.unlock();
  const VkPipeline pipeline = entry.compute ? makeCompute(entry) : makeGraphics(entry);
  lock.lock();
  entry.pipeline = pipeline;
  entry.state = State::Ready;
  --g_pipelines->making;
  g_pipelines->made.notify_all();
}

void workerLoop() {
  Pipelines &p = *g_pipelines;
  std::unique_lock<std::mutex> lock(p.mutex);
  for (;;) {
    p.work.wait(lock, [&] { return p.stop || !p.queue.empty(); });
    if (p.stop)
      return;
    PipelineEntry *entry = p.queue.front();
    p.queue.pop_front();
    entry->state = State::Making;
    make(*entry, lock);
  }
}

// What says nothing left out, for two descriptions of one pipeline to be equal: the colors after the first None, and
// how they blend
PipelineDesc plain(PipelineDesc desc) {
  bool used = true;
  for (size_t i = 0; i < desc.colors.size(); ++i) {
    used = used && desc.colors[i] != Format::None;
    if (!used) {
      desc.colors[i] = Format::None;
      desc.blends[i] = Blend::None;
    }
  }
  return desc;
}

// The entry for a description, new or not; 0 when a shader of it is gone
uint32_t entryFor(const PipelineDesc &asked, bool compute) {
  Pipelines &p = *g_pipelines;
  const PipelineDesc desc = plain(asked);
  const auto found = p.byDesc.find(desc);
  if (found != p.byDesc.end())
    return found->second;
  const ShaderEntry *vertex = p.shaders.find(desc.vertex.id), *fragment = p.shaders.find(desc.fragment.id);
  if (!vertex || (desc.fragment && !fragment))
    return 0;
  PipelineEntry entry;
  entry.desc = desc;
  entry.compute = compute;
  entry.shaders[0] = *vertex;
  if (fragment)
    entry.shaders[1] = *fragment;
  for (size_t i = 0; i < desc.colors.size() && desc.colors[i] != Format::None; ++i)
    entry.formats.push_back(vulkanFormat(desc.colors[i]));
  const uint32_t id = p.entries.add(std::move(entry));
  p.byDesc.emplace(desc, id);
  return id;
}

Pipeline readyPipeline(uint32_t id) {
  Pipelines &p = *g_pipelines;
  PipelineEntry *entry = p.entries.find(id);
  if (!entry)
    return {};
  std::unique_lock<std::mutex> lock(p.mutex);
  if (entry->state == State::Waiting) { // not begun by a thread: made here, now
    const auto queued = std::find(p.queue.begin(), p.queue.end(), entry);
    if (queued != p.queue.end())
      p.queue.erase(queued);
    else if (!entry->compute)
      ++p.unprepared;
    entry->state = State::Making;
    make(*entry, lock);
  }
  p.made.wait(lock, [&] { return entry->state == State::Ready; });
  return {entry->pipeline ? id : 0};
}

void loadCache() {
  Pipelines &p = *g_pipelines;
  std::vector<uint8_t> data;
  if (!g_cachePath.empty() && !FileCache::Reader(g_cachePath).array(data))
    data.clear();
  VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  info.initialDataSize = data.size(); // the driver ignores what another one, or another version, has written
  info.pInitialData = data.data();
  check(vkCreatePipelineCache(context().device, &info, nullptr, &p.cache), "vkCreatePipelineCache");
}

void saveCache() {
  Pipelines &p = *g_pipelines;
  size_t size = 0;
  if (g_cachePath.empty() || vkGetPipelineCacheData(context().device, p.cache, &size, nullptr) != VK_SUCCESS)
    return;
  if (size > g_cacheMaxBytes) {
    std::error_code error;
    std::filesystem::remove(g_cachePath, error);
    return;
  }
  std::vector<uint8_t> data(size);
  if (vkGetPipelineCacheData(context().device, p.cache, &size, data.data()) != VK_SUCCESS)
    return;
  FileCache::Writer writer(g_cachePath);
  data.resize(size);
  writer.array(data);
  writer.commit();
}

} // namespace

bool startPipelines() {
  g_pipelines = new Pipelines;
  loadCache();
  // Not all the processors: the game goes on meanwhile
  const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
  for (unsigned i = 0; i < threads; ++i)
    g_pipelines->threads.emplace_back(workerLoop);
  return true;
}

void stopPipelines() {
  if (!g_pipelines)
    return;
  Pipelines &p = *g_pipelines;
  {
    const std::lock_guard<std::mutex> lock(p.mutex);
    p.stop = true;
    p.queue.clear();
  }
  p.work.notify_all();
  for (std::thread &thread : p.threads)
    thread.join();
  saveCache();
  runDeletions(true); // of pipelines whose shaders are gone
  for (uint32_t id = 1; id < p.entries.end(); ++id)
    if (const PipelineEntry *entry = p.entries.find(id))
      vkDestroyPipeline(context().device, entry->pipeline, nullptr);
  for (uint32_t id = 1; id < p.shaders.end(); ++id)
    if (const ShaderEntry *shader = p.shaders.find(id))
      vkDestroyShaderModule(context().device, shader->module, nullptr);
  vkDestroyPipelineCache(context().device, p.cache, nullptr);
  delete g_pipelines;
  g_pipelines = nullptr;
}

VkPipeline handleOf(Pipeline pipeline) {
  const PipelineEntry *entry = g_pipelines->entries.find(pipeline.id);
  return entry ? entry->pipeline : VK_NULL_HANDLE;
}

// --- The public functions ---

bool PipelineDesc::operator==(const PipelineDesc &other) const {
  return vertex == other.vertex && fragment == other.fragment && colors == other.colors && blends == other.blends &&
         depth == other.depth && samples == other.samples && topology == other.topology &&
         alphaToCoverage == other.alphaToCoverage;
}

void setPipelineCachePath(const std::string &path, size_t maxBytes) {
  g_cachePath = path;
  g_cacheMaxBytes = maxBytes;
}

Shader createShader(Stage stage, const std::vector<uint32_t> &spirv, const char *name) {
  ShaderEntry shader;
  shader.stage = stage;
  shader.name = name;
  VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  info.codeSize = spirv.size() * sizeof(uint32_t);
  info.pCode = spirv.data();
  if (spirv.empty() ||
      !check(vkCreateShaderModule(context().device, &info, nullptr, &shader.module), "vkCreateShaderModule"))
    return {};
  setName(VK_OBJECT_TYPE_SHADER_MODULE, reinterpret_cast<uint64_t>(shader.module), shader.name);
  return {g_pipelines->shaders.add(std::move(shader))};
}

void destroy(Shader &shader) {
  if (!running()) {
    shader = {};
    return;
  }
  Pipelines &p = *g_pipelines;
  const uint32_t id = shader.id;
  shader = {};
  const ShaderEntry *entry = p.shaders.find(id);
  if (!entry)
    return;
  for (auto it = p.byDesc.begin(); it != p.byDesc.end();) {
    if (it->first.vertex.id != id && it->first.fragment.id != id) {
      ++it;
      continue;
    }
    const uint32_t pipeline = it->second;
    PipelineEntry *made = p.entries.find(pipeline);
    std::unique_lock<std::mutex> lock(p.mutex);
    const auto queued = std::find(p.queue.begin(), p.queue.end(), made);
    if (queued != p.queue.end())
      p.queue.erase(queued);
    p.made.wait(lock, [&] { return made->state != State::Making; }); // a thread is reading the shader
    lock.unlock();
    whenDone([pipeline, handle = made->pipeline] {
      vkDestroyPipeline(context().device, handle, nullptr);
      g_pipelines->entries.hide(pipeline);
      g_pipelines->entries.free(pipeline);
    });
    it = p.byDesc.erase(it);
  }
  vkDestroyShaderModule(context().device, entry->module, nullptr);
  p.shaders.hide(id);
  p.shaders.free(id);
}

Pipeline pipeline(const PipelineDesc &desc) { return readyPipeline(entryFor(desc, false)); }

Pipeline computePipeline(Shader shader) {
  PipelineDesc desc;
  desc.vertex = shader;
  return readyPipeline(entryFor(desc, true));
}

namespace {
void prepare(const PipelineDesc &desc, bool compute) {
  Pipelines &p = *g_pipelines;
  const size_t known = p.byDesc.size();
  PipelineEntry *entry = p.entries.find(entryFor(desc, compute));
  if (!entry || p.byDesc.size() == known) // asked for before
    return;
  {
    const std::lock_guard<std::mutex> lock(p.mutex);
    p.queue.push_back(entry);
  }
  p.work.notify_one();
}
} // namespace

void preparePipeline(const PipelineDesc &desc) { prepare(desc, false); }

void prepareComputePipeline(Shader shader) {
  PipelineDesc desc;
  desc.vertex = shader;
  prepare(desc, true);
}

bool isReady(const PipelineDesc &desc) {
  Pipelines &p = *g_pipelines;
  const auto found = p.byDesc.find(plain(desc));
  if (found == p.byDesc.end())
    return false;
  const std::lock_guard<std::mutex> lock(p.mutex);
  return p.entries.find(found->second)->state == State::Ready;
}

size_t pipelinesWaiting() {
  const std::lock_guard<std::mutex> lock(g_pipelines->mutex);
  return g_pipelines->queue.size() + g_pipelines->making;
}

size_t pipelinesUnprepared() {
  const std::lock_guard<std::mutex> lock(g_pipelines->mutex);
  return g_pipelines->unprepared;
}

} // namespace gpu
