// Buffers, and the memory a frame gives out

#include "foundation/logger.h"
#include "gpu/context.h"
#include <algorithm>
#include <memory>

namespace gpu {
namespace {

enum class Use { Gpu, FrameBlock, ReadBack };

uint32_t createEntry(size_t bytes, Use use, const char *name) {
  Context &c = context();
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = std::max<size_t>(bytes, 4);
  info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
               VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
               VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  VmaAllocationCreateInfo memory{};
  memory.usage = VMA_MEMORY_USAGE_AUTO;
  memory.requiredFlags = use == Use::Gpu ? 0 : VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  memory.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                 (use == Use::ReadBack ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                       : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  if (use == Use::Gpu) // seen by the CPU only where that costs the GPU nothing (one memory for both)
    memory.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT;

  BufferEntry entry;
  entry.name = name;
  entry.size = info.size;
  VmaAllocationInfo allocated{};
  // allocate() aligns within a block, so the block itself is aligned to the most it may be asked for
  if (!check(vmaCreateBufferWithAlignment(c.allocator, &info, &memory, kBlockAlignment, &entry.buffer, &entry.memory,
                                          &allocated),
             "vmaCreateBuffer")) {
    LOG_E("[GPU] No memory for buffer '%s' (%zu bytes)", name, bytes);
    return 0;
  }
  VkMemoryPropertyFlags properties = 0;
  vmaGetAllocationMemoryProperties(c.allocator, entry.memory, &properties);
  if (properties & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
    entry.data = static_cast<uint8_t *>(allocated.pMappedData);
  VkBufferDeviceAddressInfo address{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
  address.buffer = entry.buffer;
  entry.address = vkGetBufferDeviceAddress(c.device, &address);
  setName(VK_OBJECT_TYPE_BUFFER, reinterpret_cast<uint64_t>(entry.buffer), entry.name);
  return c.buffers.add(std::move(entry));
}

void destroyNow(uint32_t id) {
  Context &c = context();
  if (const BufferEntry *entry = c.buffers.find(id)) {
    vmaDestroyBuffer(c.allocator, entry->buffer, entry->memory);
    c.buffers.hide(id);
    c.buffers.free(id);
  }
}

void destroyLargeBlocks(Frame &frame) {
  for (Buffer block : frame.largeBlocks)
    destroyNow(block.id);
  frame.largeBlocks.clear();
}

Buffer createBlock(size_t bytes, const char *name) {
  Context &c = context();
  const auto create = [&] {
    return Buffer{c.simulated == Failure::OutOfMemory ? 0 : createEntry(bytes, Use::FrameBlock, name)};
  };
  if (const Buffer block = create())
    return block;
  // Once more, with what waits for the GPU to be done with it let go of
  waitFor(c.submitted);
  runDeletions();
  for (Frame &frame : c.frames)
    if (&frame != &c.frame())
      destroyLargeBlocks(frame);
  return create();
}

// The GPU has no memory for it: the frame will not be drawn, but whoever asked writes into something
Slice standIn(size_t bytes, size_t alignment) {
  setFailure(Failure::OutOfMemory);
  size_t space = bytes + alignment;
  void *data = context().frame().standIns.emplace_back(new uint8_t[space]).get();
  Slice slice;
  slice.data = std::align(alignment, bytes, data, space);
  return slice;
}

} // namespace

void stopMemory() {
  for (uint32_t id = 1; id < context().buffers.end(); ++id)
    destroyNow(id);
}

void recycleMemory(Frame &frame) {
  destroyLargeBlocks(frame);
  frame.standIns.clear();
  frame.block = 0;
  frame.blockUsed = 0;
}

Reading readBack(size_t bytes, const std::function<void(VkBuffer)> &recordCopy) {
  Context &c = context();
  Reading reading;
  reading.buffer = {createEntry(bytes, Use::ReadBack, "read back")};
  if (!reading.buffer)
    return {};
  reading.bytes = bytes;
  reading.work = recorded();
  recordCopy(c.buffers.find(reading.buffer.id)->buffer);
  VkMemoryBarrier2 toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  toHost.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  toHost.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  toHost.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
  toHost.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.memoryBarrierCount = 1;
  dependency.pMemoryBarriers = &toHost;
  vkCmdPipelineBarrier2(c.commands, &dependency);
  return reading;
}

// --- The public functions ---

Buffer createBuffer(size_t bytes, const void *data, const char *name) {
  const Buffer buffer{createEntry(bytes, Use::Gpu, name)};
  if (!buffer || !data || bytes == 0)
    return buffer;
  if (uint8_t *memory = context().buffers.find(buffer.id)->data)
    std::memcpy(memory, data, bytes); // nothing on the GPU reads it yet
  else
    upload(buffer, data, bytes);
  return buffer;
}

void destroy(Buffer &buffer) {
  if (!running()) {
    buffer = {};
    return;
  }
  Context &c = context();
  const uint32_t id = buffer.id;
  buffer = {};
  BufferEntry *entry = c.buffers.find(id);
  if (!entry)
    return;
  c.buffers.hide(id);
  whenDone([id, handle = entry->buffer, memory = entry->memory] {
    vmaDestroyBuffer(context().allocator, handle, memory);
    context().buffers.free(id);
  });
}

void upload(Buffer buffer, const void *data, size_t bytes, size_t offset) {
  Context &c = context();
  const BufferEntry *entry = c.buffers.find(buffer.id);
  if (!entry || bytes == 0)
    return;
  if (offset + bytes > entry->size) {
    LOG_E("[GPU] Upload past the end of buffer '%s' (%zu bytes at %zu of %zu)", entry->name.c_str(), bytes, offset,
          entry->size);
    return;
  }
  const Slice staging = allocateIfAny(bytes);
  if (!staging.buffer)
    return;
  std::memcpy(staging.data, data, bytes);
  VkMemoryBarrier2 around{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.memoryBarrierCount = 1;
  dependency.pMemoryBarriers = &around;
  // After the frames that still use what was there, and an earlier upload to the same place
  around.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  around.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  around.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  around.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier2(c.early, &dependency);
  const VkBufferCopy region{staging.offset, offset, bytes};
  vkCmdCopyBuffer(c.early, c.buffers.find(staging.buffer.id)->buffer, entry->buffer, 1, &region);
  around.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  around.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  around.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  around.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
  vkCmdPipelineBarrier2(c.early, &dependency);
}

uint64_t address(Buffer buffer) {
  const BufferEntry *entry = context().buffers.find(buffer.id);
  return entry ? entry->address : 0;
}

std::vector<uint8_t> read(Buffer buffer, size_t bytes, size_t offset) {
  Context &c = context();
  const BufferEntry *entry = c.buffers.find(buffer.id);
  if (!entry || bytes == 0 || offset + bytes > entry->size || !outsidePass("read()"))
    return {};
  Reading reading = readBack(bytes, [&](VkBuffer target) {
    const VkBufferCopy region{offset, 0, bytes};
    vkCmdCopyBuffer(c.commands, entry->buffer, target, 1, &region);
  });
  return finishReading(reading);
}

std::vector<uint8_t> finishReading(Reading &reading) {
  const BufferEntry *entry = context().buffers.find(reading.buffer.id);
  std::vector<uint8_t> bytes;
  if (entry) {
    if (!isDone(reading.work))
      finish();
    if (failure() == Failure::None) // else it was never copied there
      bytes.assign(entry->data, entry->data + reading.bytes);
    if (reading.blueFirst)
      for (size_t i = 0; i + 3 < bytes.size(); i += 4)
        std::swap(bytes[i], bytes[i + 2]);
  }
  destroy(reading.buffer);
  reading = {};
  return bytes;
}

Slice allocateIfAny(size_t bytes, size_t alignment) {
  Context &c = context();
  Frame &frame = c.frame();
  const auto sliceOf = [&](Buffer block, size_t offset) {
    const BufferEntry &entry = *c.buffers.find(block.id);
    return Slice{entry.data + offset, entry.address + offset, block, offset};
  };
  if (bytes > kBlockSize) {
    const Buffer block = createBlock(bytes, "frame memory (large)");
    if (!block)
      return {};
    frame.largeBlocks.push_back(block);
    return sliceOf(block, 0);
  }
  if (alignment > kBlockAlignment) {
    LOG_E("[GPU] Frame memory aligned to %zu bytes: %zu is the most", alignment, kBlockAlignment);
    return {};
  }
  size_t offset = (frame.blockUsed + alignment - 1) / alignment * alignment;
  if (frame.block < frame.blocks.size() && offset + bytes > kBlockSize) {
    ++frame.block;
    offset = 0;
  }
  if (frame.block == frame.blocks.size()) {
    const Buffer block = createBlock(kBlockSize, "frame memory");
    if (!block)
      return {};
    frame.blocks.push_back(block);
    offset = 0;
  }
  frame.blockUsed = offset + bytes;
  return sliceOf(frame.blocks[frame.block], offset);
}

Slice allocate(size_t bytes, size_t alignment) {
  const Slice slice = allocateIfAny(bytes, alignment);
  return slice.data ? slice : standIn(bytes, alignment);
}

} // namespace gpu
