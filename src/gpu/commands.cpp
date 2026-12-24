// Passes, draws and compute

#include "foundation/logger.h"
#include "gpu/context.h"

namespace gpu {
namespace {

constexpr VkPipelineStageFlags2 kDepthStages =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

VkAttachmentLoadOp loadOf(Load load) {
  return load == Load::Keep    ? VK_ATTACHMENT_LOAD_OP_LOAD
         : load == Load::Clear ? VK_ATTACHMENT_LOAD_OP_CLEAR
                               : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
}

// The stage and access a pass writes a target with
void writtenBy(const TextureEntry &entry, VkPipelineStageFlags2 &stages, VkAccessFlags2 &access) {
  if (isDepth(entry.desc.format)) {
    stages = kDepthStages;
    access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  } else {
    stages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    access = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  }
}

VkImageLayout layoutOf(const TextureEntry &entry) {
  return isDepth(entry.desc.format) ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL
                                    : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

// Takes one face of a target for the pass, and notes how to give it back
void take(const TextureEntry &entry, int layer, int level, bool keep, std::vector<VkImageMemoryBarrier2> &before) {
  VkImageMemoryBarrier2 taken =
      barrier(entry, keep ? entry.rest : VK_IMAGE_LAYOUT_UNDEFINED, layoutOf(entry), level, 1, layer, 1);
  VkPipelineStageFlags2 stages = 0;
  VkAccessFlags2 access = 0;
  writtenBy(entry, stages, access);
  taken.srcStageMask = kReadDrawn | stages; // whoever read it, or drew into it when no one has read it since
  taken.srcAccessMask =
      access & (VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
  taken.dstStageMask = stages;
  taken.dstAccessMask = access;
  before.push_back(taken);

  VkImageMemoryBarrier2 given = taken;
  given.oldLayout = taken.newLayout;
  given.newLayout = entry.rest;
  given.srcStageMask = stages;
  given.srcAccessMask = taken.srcAccessMask;
  given.dstStageMask = kReadDrawn | stages;
  given.dstAccessMask = kReadAccess | access;
  context().pass.after.push_back(given);
}

// False when a texture of it is gone
bool attach(const char *pass, const Target &target, VkRenderingAttachmentInfo &info,
            std::vector<VkImageMemoryBarrier2> &before) {
  Context &c = context();
  TextureEntry *entry = c.textures.find(target.texture.id);
  if (!entry || !entry->desc.target) {
    LOG_E("[GPU] Pass '%s' draws into %s", pass,
          entry ? ("'" + entry->name + "', which is no target").c_str() : "a texture that does not exist");
    return false;
  }
  info = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  info.imageView = targetView(*entry, target.layer, target.level);
  info.imageLayout = layoutOf(*entry);
  info.loadOp = loadOf(target.load);
  info.storeOp = target.store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
  if (isDepth(entry->desc.format))
    info.clearValue.depthStencil.depth = target.clear.x;
  else
    std::memcpy(info.clearValue.color.float32, &target.clear, sizeof(target.clear));
  take(*entry, target.layer, target.level, target.load == Load::Keep, before);
  if (TextureEntry *resolved = c.textures.find(target.resolve.id)) {
    info.resolveMode = isDepth(entry->desc.format) ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT : VK_RESOLVE_MODE_AVERAGE_BIT;
    info.resolveImageView = targetView(*resolved, target.resolveLayer, 0);
    info.resolveImageLayout = info.imageLayout;
    take(*resolved, target.resolveLayer, 0, false, before);
    // Resolving is done by the color stage, for depth too: it reads the samples there and writes the result
    std::vector<VkImageMemoryBarrier2> &after = c.pass.after;
    for (std::vector<VkImageMemoryBarrier2> *side : {&before, &after})
      for (size_t i = side->size() - 2; i < side->size(); ++i) { // the image's own and the resolved one's
        (*side)[i].srcStageMask |= VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        (*side)[i].dstStageMask |= VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
      }
    before[before.size() - 2].dstAccessMask |= VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
    before.back().dstAccessMask |= VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    after.back().srcAccessMask |= VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  }
  return true;
}

bool insidePass(const char *what) {
  if (context().pass.active)
    return true;
  LOG_E("[GPU] %s outside a pass", what);
  return false;
}

VkBuffer handleOf(Buffer buffer) {
  const BufferEntry *entry = context().buffers.find(buffer.id);
  return entry ? entry->buffer : VK_NULL_HANDLE;
}

// Whether a draw has all it needs: without a pass, or with a pipeline whose shader has errors, it draws nothing
bool canDraw() { return context().pass.active && context().pass.hasPipeline; }

void bindIndicesAt(Buffer buffer, size_t offset, bool wide) {
  if (const VkBuffer handle = context().pass.active ? handleOf(buffer) : VK_NULL_HANDLE)
    vkCmdBindIndexBuffer(context().commands, handle, offset, wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
}

} // namespace

// --- Passes ---

void beginPass(const PassDesc &pass) {
  Context &c = context();
  if (!outsidePass("beginPass()"))
    return;
  c.pass = {};
  std::vector<VkImageMemoryBarrier2> before;
  std::vector<VkRenderingAttachmentInfo> colors(pass.colors.size());
  VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  if (colors.size() > kMaxColors) {
    LOG_E("[GPU] Pass '%s' has more than %zu colors", pass.name, kMaxColors);
    return;
  }
  const Target &first = pass.colors.empty() ? pass.depth : pass.colors[0];
  for (size_t i = 0; i < colors.size(); ++i)
    if (!attach(pass.name, pass.colors[i], colors[i], before))
      return;
  c.pass.hasDepth = static_cast<bool>(pass.depth.texture);
  if (c.pass.hasDepth && !attach(pass.name, pass.depth, depth, before))
    return;
  const TextureEntry *entry = c.textures.find(first.texture.id);
  if (!entry) {
    LOG_E("[GPU] Pass '%s' has nothing to draw into", pass.name);
    return;
  }
  c.pass.rowsDown = entry->rowsDown;
  for (size_t i = 0; i < colors.size(); ++i)
    c.pass.formats.colors[i] = descOf(pass.colors[i].texture).format;
  c.pass.formats.depth = c.pass.hasDepth ? Format::Depth : Format::None;
  c.pass.formats.samples = entry->desc.samples;
  c.pass.size = {std::max(entry->desc.width >> first.level, 1), std::max(entry->desc.height >> first.level, 1)};
  recordBarriers(c.commands, before);
  beginLabel(pass.name);
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = {static_cast<uint32_t>(c.pass.size.x), static_cast<uint32_t>(c.pass.size.y)};
  info.layerCount = 1;
  info.colorAttachmentCount = static_cast<uint32_t>(colors.size());
  info.pColorAttachments = colors.data();
  info.pDepthAttachment = c.pass.hasDepth ? &depth : nullptr;
  vkCmdBeginRendering(c.commands, &info);
  c.workedSinceMark = true;
  c.pass.active = true;

  setViewport(0, 0, c.pass.size.x, c.pass.size.y);
  setScissor(0, 0, c.pass.size.x, c.pass.size.y);
  setCulling(true);
  // Vulkan judges a triangle's turn with the rows going down, so ours are the other way around but in the window
  vkCmdSetFrontFace(c.commands, c.pass.rowsDown ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE);
  setDepth(c.pass.hasDepth ? Compare::LessEqual : Compare::Always, c.pass.hasDepth);
  setDepthBias(0.0f, 0.0f);
}

void endPass() {
  Context &c = context();
  if (!insidePass("endPass()"))
    return;
  vkCmdEndRendering(c.commands);
  endLabel();
  recordBarriers(c.commands, c.pass.after);
  c.pass.active = false;
}

bool inPass() { return context().pass.active; }
PipelineDesc passFormats() { return context().pass.formats; }

// --- State ---

void setViewport(int x, int y, int width, int height) {
  const Pass &pass = context().pass;
  VkViewport viewport{
      static_cast<float>(x), static_cast<float>(y), static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
  if (pass.rowsDown) { // a negative height turns the picture over
    viewport.y = static_cast<float>(pass.size.y - y);
    viewport.height = -viewport.height;
  }
  vkCmdSetViewport(context().commands, 0, 1, &viewport);
}

void setScissor(int x, int y, int width, int height) {
  const Pass &pass = context().pass;
  const int left = std::clamp(x, 0, pass.size.x), right = std::clamp(x + width, left, pass.size.x);
  const int bottom = std::clamp(y, 0, pass.size.y), top = std::clamp(y + height, bottom, pass.size.y);
  const VkRect2D area{{left, pass.rowsDown ? pass.size.y - top : bottom},
                      {static_cast<uint32_t>(right - left), static_cast<uint32_t>(top - bottom)}};
  vkCmdSetScissor(context().commands, 0, 1, &area);
}

void setCulling(bool enabled) {
  vkCmdSetCullMode(context().commands, enabled ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE);
}

void setDepth(Compare compare, bool write) {
  VkCommandBuffer commands = context().commands;
  VkCompareOp op = VK_COMPARE_OP_ALWAYS;
  switch (compare) {
  case Compare::Always:
    break;
  case Compare::Less:
    op = VK_COMPARE_OP_LESS;
    break;
  case Compare::LessEqual:
    op = VK_COMPARE_OP_LESS_OR_EQUAL;
    break;
  case Compare::Equal:
    op = VK_COMPARE_OP_EQUAL;
    break;
  case Compare::Never:
    op = VK_COMPARE_OP_NEVER;
    break;
  }
  vkCmdSetDepthTestEnable(commands, compare != Compare::Always || write); // the test off, nothing is written either
  vkCmdSetDepthWriteEnable(commands, write);
  vkCmdSetDepthCompareOp(commands, op);
}

void setDepthBias(float constant, float slope) {
  VkCommandBuffer commands = context().commands;
  vkCmdSetDepthBiasEnable(commands, constant != 0.0f || slope != 0.0f);
  vkCmdSetDepthBias(commands, constant, 0.0f, slope);
}

void setPipeline(Pipeline pipeline) {
  Context &c = context();
  const VkPipeline handle = handleOf(pipeline);
  c.pass.hasPipeline = handle != VK_NULL_HANDLE;
  if (handle && c.pass.active)
    vkCmdBindPipeline(c.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, handle);
}

void push(const void *data, size_t bytes) {
  Context &c = context();
  vkCmdPushConstants(c.commands, c.pipelineLayout, VK_SHADER_STAGE_ALL, 0, static_cast<uint32_t>(bytes), data);
}

void bindIndices(Buffer buffer, bool wide) { bindIndicesAt(buffer, 0, wide); }
void bindIndices(const Slice &slice, bool wide) { bindIndicesAt(slice.buffer, slice.offset, wide); }

// --- Draws and compute ---

void draw(uint32_t vertices, uint32_t instances, uint32_t firstVertex, uint32_t firstInstance) {
  if (canDraw())
    vkCmdDraw(context().commands, vertices, instances, firstVertex, firstInstance);
}

void drawIndexed(uint32_t indices, uint32_t instances, uint32_t firstIndex, int32_t vertexOffset,
                 uint32_t firstInstance) {
  if (canDraw())
    vkCmdDrawIndexed(context().commands, indices, instances, firstIndex, vertexOffset, firstInstance);
}

void drawIndexed(const Slice &commands, uint32_t count) {
  static_assert(sizeof(DrawCommand) == sizeof(VkDrawIndexedIndirectCommand));
  const VkBuffer buffer = handleOf(commands.buffer);
  if (buffer && count > 0 && canDraw())
    vkCmdDrawIndexedIndirect(context().commands, buffer, commands.offset, count, sizeof(DrawCommand));
}

void dispatch(Pipeline pipeline, const void *constants, size_t bytes, glm::uvec3 groups,
              const std::vector<Texture> &writes) {
  Context &c = context();
  const VkPipeline handle = handleOf(pipeline);
  if (!handle || !outsidePass("dispatch()"))
    return;
  std::vector<VkImageMemoryBarrier2> before, after;
  for (Texture texture : writes) {
    const TextureEntry *entry = c.textures.find(texture.id);
    if (!entry || !entry->desc.storage) {
      LOG_E("[GPU] A compute shader writes a texture not made for it (%s)", entry ? entry->name.c_str() : "none");
      return;
    }
    VkImageMemoryBarrier2 taken = barrier(*entry, entry->rest, VK_IMAGE_LAYOUT_GENERAL);
    taken.srcStageMask = kReadAny;
    taken.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    taken.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
    before.push_back(taken);
    std::swap(taken.oldLayout, taken.newLayout);
    taken.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    taken.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    taken.dstStageMask = kReadAny;
    taken.dstAccessMask = kReadAccess;
    after.push_back(taken);
  }
  // Buffers: after whoever reads or writes them, before whoever reads them next
  VkMemoryBarrier2 buffers{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  buffers.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  buffers.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  buffers.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  buffers.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  info.memoryBarrierCount = 1;
  info.pMemoryBarriers = &buffers;
  info.imageMemoryBarrierCount = static_cast<uint32_t>(before.size());
  info.pImageMemoryBarriers = before.data();
  vkCmdPipelineBarrier2(c.commands, &info);
  vkCmdBindPipeline(c.commands, VK_PIPELINE_BIND_POINT_COMPUTE, handle);
  if (bytes > 0)
    push(constants, bytes);
  vkCmdDispatch(c.commands, groups.x, groups.y, groups.z);
  c.workedSinceMark = true;
  buffers.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  buffers.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  buffers.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
  info.imageMemoryBarrierCount = static_cast<uint32_t>(after.size());
  info.pImageMemoryBarriers = after.data();
  vkCmdPipelineBarrier2(c.commands, &info);
}

} // namespace gpu
