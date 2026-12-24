// Textures and the table every shader reads them from

#include "foundation/logger.h"
#include "gpu/context.h"
#include <algorithm>

namespace gpu {
namespace {

struct FormatInfo {
  VkFormat format;
  int bytes; // of a pixel, or of a 4x4 block
  bool compressed = false;
};

FormatInfo infoOf(Format format) {
  switch (format) {
  case Format::None:
    return {VK_FORMAT_UNDEFINED, 0};
  case Format::R8:
    return {VK_FORMAT_R8_UNORM, 1};
  case Format::RG8:
    return {VK_FORMAT_R8G8_UNORM, 2};
  case Format::RGBA8:
    return {VK_FORMAT_R8G8B8A8_UNORM, 4};
  case Format::R16:
    return {VK_FORMAT_R16_UNORM, 2};
  case Format::RG16F:
    return {VK_FORMAT_R16G16_SFLOAT, 4};
  case Format::RGBA16F:
    return {VK_FORMAT_R16G16B16A16_SFLOAT, 8};
  case Format::RG11B10F:
    return {VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4};
  case Format::R32F:
    return {VK_FORMAT_R32_SFLOAT, 4};
  case Format::RGBA32F:
    return {VK_FORMAT_R32G32B32A32_SFLOAT, 16};
  case Format::BC1:
    return {VK_FORMAT_BC1_RGB_UNORM_BLOCK, 8, true};
  case Format::BC3:
    return {VK_FORMAT_BC3_UNORM_BLOCK, 16, true};
  case Format::BC5:
    return {VK_FORMAT_BC5_UNORM_BLOCK, 16, true};
  case Format::Depth:
    return {VK_FORMAT_D32_SFLOAT, 4};
  case Format::Screen:
    return {VK_FORMAT_UNDEFINED, 4}; // known once there is a window
  }
  return {VK_FORMAT_UNDEFINED, 0};
}

int layersOf(const TextureDesc &desc) {
  switch (desc.kind) {
  case TextureKind::Array:
    return desc.layers;
  case TextureKind::Cube:
    return 6;
  case TextureKind::CubeArray:
    return desc.layers * 6;
  default:
    return 1;
  }
}

VkImageViewType viewTypeOf(TextureKind kind) {
  switch (kind) {
  case TextureKind::Array:
    return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  case TextureKind::Cube:
    return VK_IMAGE_VIEW_TYPE_CUBE;
  case TextureKind::CubeArray:
    return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
  case TextureKind::Volume:
    return VK_IMAGE_VIEW_TYPE_3D;
  default:
    return VK_IMAGE_VIEW_TYPE_2D;
  }
}

glm::ivec2 sizeOfLevel(const TextureDesc &desc, int level) {
  return {std::max(desc.width >> level, 1), std::max(desc.height >> level, 1)};
}

VkSampler samplerFor(const Sampling &sampling) {
  Context &c = context();
  const float anisotropy = std::clamp(sampling.anisotropy, 1.0f, c.limits.maxAnisotropy);
  const uint64_t key = static_cast<uint64_t>(sampling.filter) | static_cast<uint64_t>(sampling.mipmaps) << 1 |
                       static_cast<uint64_t>(sampling.wrap) << 2 | static_cast<uint64_t>(sampling.compare) << 4 |
                       static_cast<uint64_t>(anisotropy) << 5;
  VkSampler &sampler = c.samplers[key];
  if (sampler)
    return sampler;
  VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  info.magFilter = info.minFilter = sampling.filter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  info.mipmapMode = sampling.mipmaps == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
  info.addressModeU = info.addressModeV = info.addressModeW =
      sampling.wrap == Wrap::Repeat  ? VK_SAMPLER_ADDRESS_MODE_REPEAT
      : sampling.wrap == Wrap::Clamp ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
                                     : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
  info.compareEnable = sampling.compare;
  info.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
  info.anisotropyEnable = anisotropy > 1.0f;
  info.maxAnisotropy = anisotropy;
  info.maxLod = VK_LOD_CLAMP_NONE;
  check(vkCreateSampler(c.device, &info, nullptr, &sampler), "vkCreateSampler");
  return sampler;
}

VkImageView createView(const TextureEntry &entry, VkImageViewType type, int level, int levels, int layer, int layers) {
  VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  info.image = entry.image;
  info.viewType = type;
  info.format = entry.format;
  info.subresourceRange = {aspectOf(entry), static_cast<uint32_t>(level), static_cast<uint32_t>(levels),
                           static_cast<uint32_t>(layer), static_cast<uint32_t>(layers)};
  VkImageView view = VK_NULL_HANDLE;
  check(vkCreateImageView(context().device, &info, nullptr, &view), "vkCreateImageView");
  return view;
}

// --- The table ---

void writeTable(VkDescriptorSet table, const std::vector<TableWrite> &writes) {
  std::vector<VkDescriptorImageInfo> images(writes.size());
  std::vector<VkWriteDescriptorSet> sets(writes.size());
  for (size_t i = 0; i < writes.size(); ++i) {
    images[i] = {writes[i].sampler, writes[i].view,
                 writes[i].storage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    sets[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    sets[i].dstSet = table;
    sets[i].dstBinding = writes[i].storage ? 1 : 0;
    sets[i].dstArrayElement = writes[i].place;
    sets[i].descriptorCount = 1;
    sets[i].descriptorType =
        writes[i].storage ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sets[i].pImageInfo = &images[i];
  }
  vkUpdateDescriptorSets(context().device, static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
}

uint32_t pendingKey(uint32_t place, bool storage) { return place * 2 + (storage ? 1 : 0); }

// Now in the copy of the frame being recorded, which the GPU has not begun; in the others when their turn comes
void setPlace(const TableWrite &write) {
  Context &c = context();
  for (Frame &frame : c.frames)
    if (&frame != &c.frame())
      frame.tableWrites[pendingKey(write.place, write.storage)] = write;
  writeTable(c.frame().table, {write});
}

void putInTable(uint32_t id, TextureEntry &entry) {
  setPlace({id, entry.view, samplerFor(entry.desc.sampling), false});
  if (entry.desc.storage)
    setPlace({id, targetView(entry, 0, 0), VK_NULL_HANDLE, true});
}

bool createTable() {
  Context &c = context();
  std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
  bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextures, VK_SHADER_STAGE_ALL, nullptr};
  bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kMaxTextures, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  const VkDescriptorBindingFlags flag =
      VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
  const std::array<VkDescriptorBindingFlags, 2> flags{flag, flag};
  VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
  flagsInfo.bindingCount = static_cast<uint32_t>(flags.size());
  flagsInfo.pBindingFlags = flags.data();
  VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  layout.pNext = &flagsInfo;
  layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
  layout.bindingCount = static_cast<uint32_t>(bindings.size());
  layout.pBindings = bindings.data();
  if (!check(vkCreateDescriptorSetLayout(c.device, &layout, nullptr, &c.tableLayout), "vkCreateDescriptorSetLayout"))
    return false;

  const std::array<VkDescriptorPoolSize, 2> sizes{
      {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextures * kFramesInFlight},
       {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kMaxTextures * kFramesInFlight}}};
  VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pool.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
  pool.maxSets = kFramesInFlight;
  pool.poolSizeCount = static_cast<uint32_t>(sizes.size());
  pool.pPoolSizes = sizes.data();
  if (!check(vkCreateDescriptorPool(c.device, &pool, nullptr, &c.tablePool), "vkCreateDescriptorPool"))
    return false;
  for (Frame &frame : c.frames) {
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set.descriptorPool = c.tablePool;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &c.tableLayout;
    if (!check(vkAllocateDescriptorSets(c.device, &set, &frame.table), "vkAllocateDescriptorSets"))
      return false;
  }

  VkPushConstantRange push{VK_SHADER_STAGE_ALL, 0, kMaxPush};
  VkPipelineLayoutCreateInfo pipeline{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipeline.setLayoutCount = 1;
  pipeline.pSetLayouts = &c.tableLayout;
  pipeline.pushConstantRangeCount = 1;
  pipeline.pPushConstantRanges = &push;
  return check(vkCreatePipelineLayout(c.device, &pipeline, nullptr, &c.pipelineLayout), "vkCreatePipelineLayout");
}

void destroyEntry(const TextureEntry &entry) {
  Context &c = context();
  vkDestroyImageView(c.device, entry.view, nullptr);
  for (const auto &[key, view] : entry.targetViews)
    vkDestroyImageView(c.device, view, nullptr);
  if (entry.memory)
    vmaDestroyImage(c.allocator, entry.image, entry.memory);
}

// --- Creating ---

bool isPossible(const TextureDesc &desc, const VkImageCreateInfo &info) {
  VkImageFormatProperties properties;
  const VkResult result = vkGetPhysicalDeviceImageFormatProperties(context().physical, info.format, info.imageType,
                                                                   info.tiling, info.usage, info.flags, &properties);
  if (result == VK_SUCCESS && info.extent.width <= properties.maxExtent.width &&
      info.extent.height <= properties.maxExtent.height && info.extent.depth <= properties.maxExtent.depth &&
      info.arrayLayers <= properties.maxArrayLayers && (info.samples & properties.sampleCounts))
    return true;
  LOG_E("[GPU] This GPU has no texture like '%s': %dx%d, %d layers, %d samples, format %d", desc.name, desc.width,
        desc.height, desc.layers, desc.samples, static_cast<int>(desc.format));
  return false;
}

// Whether what is asked for makes sense, whatever the GPU
bool isSensible(const TextureDesc &desc) {
  const bool volume = desc.kind == TextureKind::Volume;
  if (desc.width < 1 || desc.height < 1 || desc.layers < 1 || desc.levels < 1)
    return false;
  if (volume && desc.target) {
    LOG_E("[GPU] Texture '%s': a pass does not draw into a volume, a compute shader writes it", desc.name);
    return false;
  }
  const int longest = std::max({desc.width, desc.height, volume ? desc.layers : 1});
  if ((longest >> (desc.levels - 1)) == 0 || desc.samples < 1 || (desc.samples & (desc.samples - 1)) != 0) {
    LOG_E("[GPU] Texture '%s' (%dx%d) cannot have %d levels and %d samples", desc.name, desc.width, desc.height,
          desc.levels, desc.samples);
    return false;
  }
  return true;
}

// Whether a texture has that level and that layer (a volume's slice)
bool hasPlace(const TextureEntry &entry, int level, int layer) {
  if (level < 0 || level >= entry.desc.levels || layer < 0)
    return false;
  const bool volume = entry.desc.kind == TextureKind::Volume;
  return layer < (volume ? std::max(entry.desc.layers >> level, 1) : layersOf(entry.desc));
}

// The first thing the GPU does with a texture: takes it to the layout it rests in, a target cleared
void prepare(const TextureEntry &entry) {
  Context &c = context();
  VkImageMemoryBarrier2 toRest = barrier(entry, VK_IMAGE_LAYOUT_UNDEFINED, entry.rest);
  toRest.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
  toRest.dstStageMask = kReadAny;
  toRest.dstAccessMask = kReadAccess;
  if (entry.desc.target) {
    VkImageMemoryBarrier2 toClear = barrier(entry, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    toClear.dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
    toClear.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    recordBarriers(c.early, {toClear});
    if (isDepth(entry.desc.format)) {
      const VkClearDepthStencilValue one{1.0f, 0};
      vkCmdClearDepthStencilImage(c.early, entry.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1,
                                  &toClear.subresourceRange);
    } else {
      const VkClearColorValue black{};
      vkCmdClearColorImage(c.early, entry.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1,
                           &toClear.subresourceRange);
    }
    toRest.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toRest.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
    toRest.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  }
  recordBarriers(c.early, {toRest});
}

} // namespace

// --- Shared with the other files ---

bool startTextures() { return createTable(); }

void fillPlaceNone() {
  TextureDesc desc;
  desc.name = "white";
  const Texture white = createTexture(desc);
  const uint32_t pixel = 0xFFFFFFFFu;
  upload(white, &pixel, sizeof(pixel));
  if (TextureEntry *entry = context().textures.find(white.id))
    putInTable(0, *entry);
}

void stopTextures() {
  Context &c = context();
  for (uint32_t id = 1; id < c.textures.end(); ++id)
    if (const TextureEntry *entry = c.textures.find(id))
      destroyEntry(*entry);
  for (const auto &[key, sampler] : c.samplers)
    vkDestroySampler(c.device, sampler, nullptr);
  vkDestroyPipelineLayout(c.device, c.pipelineLayout, nullptr);
  vkDestroyDescriptorPool(c.device, c.tablePool, nullptr);
  vkDestroyDescriptorSetLayout(c.device, c.tableLayout, nullptr);
}

void applyTableWrites(Frame &frame) {
  std::vector<TableWrite> writes;
  for (const auto &[key, write] : frame.tableWrites)
    writes.push_back(write);
  frame.tableWrites.clear();
  if (!writes.empty())
    writeTable(frame.table, writes);
}

VkFormat vulkanFormat(Format format) {
  return format == Format::Screen ? context().screenFormat : infoOf(format).format;
}

VkImageAspectFlags aspectOf(const TextureEntry &entry) {
  return isDepth(entry.desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

VkImageMemoryBarrier2 barrier(const TextureEntry &entry, VkImageLayout from, VkImageLayout to, int level, int levels,
                              int layer, int layers) {
  VkImageMemoryBarrier2 result{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  result.oldLayout = from;
  result.newLayout = to;
  result.srcQueueFamilyIndex = result.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  result.image = entry.image;
  result.subresourceRange = {aspectOf(entry), static_cast<uint32_t>(level), static_cast<uint32_t>(levels),
                             static_cast<uint32_t>(layer), static_cast<uint32_t>(layers)};
  return result;
}

void recordBarriers(VkCommandBuffer commands, const std::vector<VkImageMemoryBarrier2> &barriers) {
  if (barriers.empty())
    return;
  VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  info.imageMemoryBarrierCount = static_cast<uint32_t>(barriers.size());
  info.pImageMemoryBarriers = barriers.data();
  vkCmdPipelineBarrier2(commands, &info);
}

VkImageView targetView(TextureEntry &entry, int layer, int level) {
  VkImageView &view = entry.targetViews[static_cast<uint32_t>(layer) << 8 | static_cast<uint32_t>(level)];
  if (!view) {
    const bool volume = entry.desc.kind == TextureKind::Volume; // a compute shader writes the whole of it
    view = createView(entry, volume ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D, level, 1, layer, 1);
  }
  return view;
}

// --- The public functions ---

size_t bytesOf(Format format, int width, int height) {
  const FormatInfo info = infoOf(format);
  const size_t columns = static_cast<size_t>(info.compressed ? (width + 3) / 4 : width);
  const size_t rows = static_cast<size_t>(info.compressed ? (height + 3) / 4 : height);
  return columns * rows * static_cast<size_t>(info.bytes);
}

bool isCompressed(Format format) { return infoOf(format).compressed; }
bool isDepth(Format format) { return format == Format::Depth; }
bool isWritable(Format format) {
  VkFormatProperties properties;
  vkGetPhysicalDeviceFormatProperties(context().physical, vulkanFormat(format), &properties);
  return properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
}

Texture createTexture(const TextureDesc &desc) {
  if (!isSensible(desc))
    return {};
  Context &c = context();
  TextureEntry entry;
  entry.desc = desc;
  entry.name = desc.name;
  entry.format = vulkanFormat(desc.format);

  const bool volume = desc.kind == TextureKind::Volume;
  const bool cube = desc.kind == TextureKind::Cube || desc.kind == TextureKind::CubeArray;
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
  info.imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
  info.format = entry.format;
  info.extent = {static_cast<uint32_t>(desc.width), static_cast<uint32_t>(desc.height),
                 static_cast<uint32_t>(volume ? desc.layers : 1)};
  info.mipLevels = static_cast<uint32_t>(desc.levels);
  info.arrayLayers = static_cast<uint32_t>(layersOf(desc));
  info.samples = static_cast<VkSampleCountFlagBits>(desc.samples);
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (desc.target)
    info.usage |=
        isDepth(desc.format) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if (desc.storage)
    info.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
  if (!isPossible(desc, info))
    return {};
  if (c.textures.end() >= kMaxTextures && c.textures.freeCount() == 0) {
    LOG_E("[GPU] No place left for texture '%s': there are %u already", desc.name, kMaxTextures);
    return {};
  }

  VmaAllocationCreateInfo memory{};
  memory.usage = VMA_MEMORY_USAGE_AUTO;
  if (desc.target) // large and made anew with the window's size: memory of its own does not leave holes
    memory.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
  if (!check(vmaCreateImage(c.allocator, &info, &memory, &entry.image, &entry.memory, nullptr), "vmaCreateImage")) {
    LOG_E("[GPU] No memory for texture '%s' (%dx%d)", desc.name, desc.width, desc.height);
    return {};
  }
  setName(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<uint64_t>(entry.image), entry.name);
  entry.view = createView(entry, viewTypeOf(desc.kind), 0, desc.levels, 0, layersOf(desc));
  prepare(entry);
  const uint32_t id = c.textures.add(std::move(entry));
  TextureEntry &added = *c.textures.find(id);
  added.desc.name = added.name.c_str(); // the caller's may not last
  putInTable(id, added);
  return {id};
}

void destroy(Texture &texture) {
  if (!running()) {
    texture = {};
    return;
  }
  Context &c = context();
  const uint32_t id = texture.id;
  TextureEntry *entry = c.textures.find(id);
  texture = {};
  if (!entry)
    return;
  c.textures.hide(id);
  for (Frame &frame : c.frames) // no one will read it from there
    for (const bool storage : {false, true})
      frame.tableWrites.erase(pendingKey(id, storage));
  whenDone([id, entry = std::move(*entry)] {
    destroyEntry(entry);
    context().textures.free(id);
  });
}

const TextureDesc &descOf(Texture texture) {
  static const TextureDesc kNone{TextureKind::Flat, Format::None, 0, 0, 0, 0, 0};
  const TextureEntry *entry = context().textures.find(texture.id);
  return entry ? entry->desc : kNone;
}

void upload(Texture texture, const void *data, size_t bytes, int level, int layer, int y, int rows) {
  Context &c = context();
  const TextureEntry *entry = c.textures.find(texture.id);
  if (!entry)
    return;
  if (!hasPlace(*entry, level, layer) || entry->desc.samples > 1) {
    LOG_E("[GPU] '%s' has no level %d of layer %d to upload to", entry->name.c_str(), level, layer);
    return;
  }
  const glm::ivec2 size = sizeOfLevel(entry->desc, level);
  if (rows <= 0)
    rows = size.y - y;
  // Compressed rows come in fours, but for the last ones
  const bool whole = !isCompressed(entry->desc.format) || (y % 4 == 0 && (rows % 4 == 0 || y + rows == size.y));
  if (!whole || bytes != bytesOf(entry->desc.format, size.x, rows) || y < 0 || y + rows > size.y) {
    LOG_E("[GPU] Upload to '%s' (level %d) of %zu bytes, not the %zu its rows take", entry->name.c_str(), level, bytes,
          bytesOf(entry->desc.format, size.x, rows));
    return;
  }
  const Slice staging = allocateIfAny(bytes);
  if (!staging.buffer)
    return;
  std::memcpy(staging.data, data, bytes);

  const bool volume = entry->desc.kind == TextureKind::Volume;
  const int arrayLayer = volume ? 0 : layer;
  VkImageMemoryBarrier2 before =
      barrier(*entry, entry->rest, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, level, 1, arrayLayer, 1);
  before.srcStageMask = kReadAny;
  before.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  before.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  VkBufferImageCopy region{};
  region.bufferOffset = staging.offset;
  region.imageSubresource = {aspectOf(*entry), static_cast<uint32_t>(level), static_cast<uint32_t>(arrayLayer), 1};
  region.imageOffset = {0, y, volume ? layer : 0};
  region.imageExtent = {static_cast<uint32_t>(size.x), static_cast<uint32_t>(rows), 1};
  VkImageMemoryBarrier2 after = before;
  std::swap(after.oldLayout, after.newLayout);
  after.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  after.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  after.dstStageMask = kReadAny;
  after.dstAccessMask = kReadAccess;
  recordBarriers(c.early, {before});
  vkCmdCopyBufferToImage(c.early, c.buffers.find(staging.buffer.id)->buffer, entry->image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  recordBarriers(c.early, {after});
}

void generateMipmaps(Texture texture) {
  Context &c = context();
  const TextureEntry *entry = c.textures.find(texture.id);
  if (!entry || entry->desc.levels < 2)
    return;
  if (isCompressed(entry->desc.format)) {
    LOG_E("[GPU] '%s' is compressed: its smaller levels have to be uploaded", entry->name.c_str());
    return;
  }
  // What was drawn is ready where the frame has got to; what was uploaded, before the frame's drawing
  const bool drawn = entry->desc.target || entry->desc.storage;
  if (drawn && !outsidePass("generateMipmaps()"))
    return;
  VkCommandBuffer commands = drawn ? c.commands : c.early;
  const uint32_t layers = static_cast<uint32_t>(layersOf(entry->desc));
  const bool volume = entry->desc.kind == TextureKind::Volume;

  VkImageMemoryBarrier2 first = barrier(*entry, entry->rest, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1);
  first.srcStageMask = kReadAny;
  first.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  first.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
  VkImageMemoryBarrier2 others = barrier(*entry, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1);
  others.srcStageMask = kReadAny;
  others.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  others.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  recordBarriers(commands, {first, others});
  for (int level = 1; level < entry->desc.levels; ++level) {
    const glm::ivec2 from = sizeOfLevel(entry->desc, level - 1), to = sizeOfLevel(entry->desc, level);
    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<uint32_t>(level - 1), 0, layers};
    region.srcOffsets[1] = {from.x, from.y, volume ? std::max(entry->desc.layers >> (level - 1), 1) : 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<uint32_t>(level), 0, layers};
    region.dstOffsets[1] = {to.x, to.y, volume ? std::max(entry->desc.layers >> level, 1) : 1};
    vkCmdBlitImage(commands, entry->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, entry->image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
    VkImageMemoryBarrier2 written =
        barrier(*entry, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, level, 1);
    written.srcStageMask = written.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
    written.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    written.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    recordBarriers(commands, {written});
  }
  VkImageMemoryBarrier2 back = barrier(*entry, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, entry->rest);
  back.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  back.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  back.dstStageMask = drawn ? kReadDrawn : kReadAny;
  back.dstAccessMask = kReadAccess;
  recordBarriers(commands, {back});
}

void setFirstLevel(Texture texture, int level) {
  TextureEntry *entry = context().textures.find(texture.id);
  if (!entry || entry->firstLevel == level || level < 0 || level >= entry->desc.levels)
    return;
  entry->firstLevel = level;
  whenDone([view = entry->view] { vkDestroyImageView(context().device, view, nullptr); });
  entry->view =
      createView(*entry, viewTypeOf(entry->desc.kind), level, entry->desc.levels - level, 0, layersOf(entry->desc));
  putInTable(texture.id, *entry);
}

void copy(Texture from, Texture to, Filter filter, int layer, int fromLevel) {
  Context &c = context();
  const TextureEntry *source = c.textures.find(from.id), *target = c.textures.find(to.id);
  if (!source || !target || !outsidePass("copy()"))
    return;
  if (!hasPlace(*target, 0, layer)) {
    LOG_E("[GPU] '%s' has no layer %d to copy into", target->name.c_str(), layer);
    return;
  }
  if (!hasPlace(*source, fromLevel, 0)) {
    LOG_E("[GPU] '%s' has no level %d to copy", source->name.c_str(), fromLevel);
    return;
  }
  VkImageMemoryBarrier2 read = barrier(*source, source->rest, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, fromLevel, 1, 0, 1);
  read.srcStageMask = kReadAny | kAcquired;
  read.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  read.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
  VkImageMemoryBarrier2 write =
      barrier(*target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1, layer, 1);
  write.srcStageMask = kReadAny | kAcquired;
  write.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  write.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  recordBarriers(c.commands, {read, write});

  const auto offsets = [](glm::ivec2 size, bool turned, VkOffset3D *result) {
    result[0] = {0, turned ? size.y : 0, 0};
    result[1] = {size.x, turned ? 0 : size.y, 1};
  };
  VkImageBlit region{};
  region.srcSubresource = {aspectOf(*source), static_cast<uint32_t>(fromLevel), 0, 1};
  region.dstSubresource = {aspectOf(*target), 0, static_cast<uint32_t>(layer), 1};
  offsets(sizeOfLevel(source->desc, fromLevel), source->rowsDown != target->rowsDown, region.srcOffsets);
  offsets(sizeOfLevel(target->desc, 0), false, region.dstOffsets);
  c.workedSinceMark = true;
  vkCmdBlitImage(c.commands, source->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target->image,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
                 filter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);

  read = barrier(*source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, source->rest, fromLevel, 1, 0, 1);
  read.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  read.dstStageMask = kReadAny;
  read.dstAccessMask = kReadAccess;
  write = barrier(*target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, target->rest, 0, 1, layer, 1);
  write.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
  write.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  write.dstStageMask = kReadAny;
  write.dstAccessMask = kReadAccess;
  recordBarriers(c.commands, {read, write});
}

Reading startReading(Texture texture, int level, int layer) {
  Context &c = context();
  const TextureEntry *entry = c.textures.find(texture.id);
  if (!entry || !outsidePass("startReading()"))
    return {};
  if (!hasPlace(*entry, level, layer) || entry->desc.samples > 1) {
    LOG_E("[GPU] '%s' has no level %d of layer %d to read", entry->name.c_str(), level, layer);
    return {};
  }
  const glm::ivec2 size = sizeOfLevel(entry->desc, level);
  const bool volume = entry->desc.kind == TextureKind::Volume;
  const int arrayLayer = volume ? 0 : layer;
  VkImageMemoryBarrier2 before =
      barrier(*entry, entry->rest, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, level, 1, arrayLayer, 1);
  before.srcStageMask = kReadAny | kAcquired;
  before.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  before.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
  VkBufferImageCopy region{};
  region.imageSubresource = {aspectOf(*entry), static_cast<uint32_t>(level), static_cast<uint32_t>(arrayLayer), 1};
  region.imageOffset = {0, 0, volume ? layer : 0};
  region.imageExtent = {static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), 1};
  Reading reading = readBack(bytesOf(entry->desc.format, size.x, size.y), [&](VkBuffer buffer) {
    recordBarriers(c.commands, {before});
    vkCmdCopyImageToBuffer(c.commands, entry->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
    VkImageMemoryBarrier2 after = before;
    std::swap(after.oldLayout, after.newLayout);
    after.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    after.srcAccessMask = 0;
    after.dstStageMask = kReadAny;
    after.dstAccessMask = kReadAccess;
    recordBarriers(c.commands, {after});
  });
  reading.blueFirst = entry->format == VK_FORMAT_B8G8R8A8_UNORM;
  return reading;
}

std::vector<uint8_t> read(Texture texture, int level, int layer) {
  Reading reading = startReading(texture, level, layer);
  return finishReading(reading);
}

} // namespace gpu
