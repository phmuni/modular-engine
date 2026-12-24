// The window's images: getting one to draw into, and showing it

#include "foundation/logger.h"
#include "gpu/context.h"
#include <SDL3/SDL.h>
#include <algorithm>

namespace gpu {
namespace {

glm::ivec2 windowSize() {
  glm::ivec2 size{0};
  SDL_GetWindowSizeInPixels(context().window, &size.x, &size.y);
  return size; // 0 while minimized
}

VkPresentModeKHR presentMode() {
  Context &c = context();
  if (c.vsync)
    return VK_PRESENT_MODE_FIFO_KHR; // the one every driver has
  uint32_t count = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(c.physical, c.surface, &count, nullptr);
  std::vector<VkPresentModeKHR> modes(count);
  vkGetPhysicalDeviceSurfacePresentModesKHR(c.physical, c.surface, &count, modes.data());
  for (VkPresentModeKHR mode : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
    if (std::find(modes.begin(), modes.end(), mode) != modes.end())
      return mode;
  return VK_PRESENT_MODE_FIFO_KHR;
}

// The images belong to the swapchain: only what was made for them goes
void forgetImages() {
  Context &c = context();
  for (Texture image : c.screenImages) {
    for (const auto &[key, view] : c.textures.find(image.id)->targetViews)
      vkDestroyImageView(c.device, view, nullptr);
    c.textures.hide(image.id);
    c.textures.free(image.id);
  }
  c.screenImages.clear();
  for (VkSemaphore semaphore : c.rendered)
    vkDestroySemaphore(c.device, semaphore, nullptr);
  c.rendered.clear();
}

// For the window as it is now; false while it has no size
bool createSwapchain() {
  Context &c = context();
  VkSurfaceCapabilitiesKHR capabilities;
  if (!check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(c.physical, c.surface, &capabilities),
             "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
    return false;
  VkExtent2D extent = capabilities.currentExtent;
  if (extent.width == UINT32_MAX) { // the window takes the size of its images
    const glm::ivec2 size = windowSize();
    extent.width =
        std::clamp(static_cast<uint32_t>(size.x), capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
    extent.height = std::clamp(static_cast<uint32_t>(size.y), capabilities.minImageExtent.height,
                               capabilities.maxImageExtent.height);
  }
  if (extent.width == 0 || extent.height == 0)
    return false;

  vkDeviceWaitIdle(c.device); // the old images may still be drawn into or on their way to the window
  forgetImages();
  VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  info.surface = c.surface;
  info.minImageCount = std::max(capabilities.minImageCount + 1, 3u);
  if (capabilities.maxImageCount > 0)
    info.minImageCount = std::min(info.minImageCount, capabilities.maxImageCount);
  info.imageFormat = c.screenFormat;
  info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  info.imageExtent = extent;
  info.imageArrayLayers = 1;
  info.imageUsage =
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.imageUsage &= capabilities.supportedUsageFlags;
  info.preTransform = capabilities.currentTransform;
  info.compositeAlpha = capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
  info.presentMode = presentMode();
  info.clipped = VK_TRUE;
  info.oldSwapchain = c.swapchain;
  VkSwapchainKHR created = VK_NULL_HANDLE;
  const bool ok = check(vkCreateSwapchainKHR(c.device, &info, nullptr, &created), "vkCreateSwapchainKHR");
  vkDestroySwapchainKHR(c.device, c.swapchain, nullptr);
  c.swapchain = created;
  if (!ok)
    return false;

  uint32_t count = 0;
  vkGetSwapchainImagesKHR(c.device, c.swapchain, &count, nullptr);
  std::vector<VkImage> images(count);
  vkGetSwapchainImagesKHR(c.device, c.swapchain, &count, images.data());
  for (VkImage image : images) {
    TextureEntry entry;
    entry.name = "window";
    entry.desc.format = Format::Screen;
    entry.desc.width = static_cast<int>(extent.width);
    entry.desc.height = static_cast<int>(extent.height);
    entry.desc.target = true;
    entry.format = c.screenFormat;
    entry.image = image;
    entry.rest = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; // shaders cannot read it
    entry.rowsDown = true;
    const uint32_t id = c.textures.add(std::move(entry));
    TextureEntry &added = *c.textures.find(id);
    added.desc.name = added.name.c_str();
    c.screenImages.push_back({id});
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    c.rendered.push_back(VK_NULL_HANDLE);
    check(vkCreateSemaphore(c.device, &semaphore, nullptr, &c.rendered.back()), "vkCreateSemaphore");
  }
  c.screenExtent = extent;
  c.swapchainOutdated = false;
  return true;
}

// An image of the window for this frame; false when there is none to have
bool acquire() {
  Context &c = context();
  const glm::ivec2 size = windowSize();
  if (size.x == 0 || size.y == 0)
    return false;
  for (int attempt = 0; attempt < 3; ++attempt) { // the window may change between making the images and asking for one
    if ((c.swapchainOutdated || !c.swapchain) && !createSwapchain())
      return false;
    const VkResult result =
        vkAcquireNextImageKHR(c.device, c.swapchain, UINT64_MAX, c.frame().acquired, VK_NULL_HANDLE, &c.imageIndex);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
      c.swapchainOutdated = true;
      continue;
    }
    if (result == VK_SUBOPTIMAL_KHR)
      c.swapchainOutdated = true; // good for this frame
    else if (!check(result, "vkAcquireNextImageKHR"))
      return false;
    c.imageAcquired = c.waitsForImage = true;
    const TextureEntry &entry = *c.textures.find(c.screenImages[c.imageIndex].id);
    VkImageMemoryBarrier2 toRest = barrier(entry, VK_IMAGE_LAYOUT_UNDEFINED, entry.rest);
    toRest.srcStageMask = toRest.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    toRest.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    recordBarriers(c.early, {toRest});
    return true;
  }
  return false;
}

// What stands for the window's image without a window, or while it shows nothing
Texture offscreen() {
  Context &c = context();
  const glm::ivec2 size = screenSize();
  if (c.offscreen && (descOf(c.offscreen).width != size.x || descOf(c.offscreen).height != size.y))
    destroy(c.offscreen);
  if (!c.offscreen) {
    TextureDesc desc;
    desc.format = Format::Screen;
    desc.width = size.x;
    desc.height = size.y;
    desc.target = true;
    desc.sampling.wrap = Wrap::Clamp;
    desc.name = "screen";
    c.offscreen = createTexture(desc);
    if (TextureEntry *entry = c.textures.find(c.offscreen.id))
      entry->rowsDown = true;
  }
  return c.offscreen;
}

} // namespace

bool startSwapchain() {
  Context &c = context();
  if (!c.surface)
    return true;
  uint32_t count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(c.physical, c.surface, &count, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(c.physical, c.surface, &count, formats.data());
  // The engine's shaders write sRGB themselves, so the format must not convert once more
  for (VkFormat wanted : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM})
    for (const VkSurfaceFormatKHR &format : formats)
      if (format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        c.screenFormat = wanted;
        return true;
      }
  LOG_E("[GPU] The window has no 8-bit RGBA images");
  return false;
}

void stopSwapchain() {
  Context &c = context();
  forgetImages();
  if (c.swapchain)
    vkDestroySwapchainKHR(c.device, c.swapchain, nullptr);
  c.swapchain = VK_NULL_HANDLE;
}

// --- The public functions ---

void setVsync(bool enabled) {
  Context &c = context();
  c.swapchainOutdated |= c.vsync != enabled;
  c.vsync = enabled;
}

void setPresenting(bool enabled) { context().presenting = enabled; }

glm::ivec2 screenSize() {
  const Context &c = context();
  if (c.imageAcquired)
    return {static_cast<int>(c.screenExtent.width), static_cast<int>(c.screenExtent.height)};
  return c.window ? glm::max(windowSize(), glm::ivec2(1)) : c.offscreenSize;
}

Texture screen() {
  Context &c = context();
  if (c.surface && c.presenting && !c.imageAcquired && failure() == Failure::None) {
    const glm::ivec2 size = windowSize();
    if (size != glm::ivec2(static_cast<int>(c.screenExtent.width), static_cast<int>(c.screenExtent.height)))
      c.swapchainOutdated = true;
    acquire();
  }
  return c.imageAcquired ? c.screenImages[c.imageIndex] : offscreen();
}

void endFrame() {
  Context &c = context();
  if (!outsidePass("endFrame()"))
    return;
  const bool present = c.imageAcquired;
  if (present) {
    const TextureEntry &entry = *c.textures.find(c.screenImages[c.imageIndex].id);
    VkImageMemoryBarrier2 toShow = barrier(entry, entry.rest, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    toShow.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | kTransferStages;
    toShow.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    recordBarriers(c.commands, {toShow});
  }
  const bool sent = submit(present);
  if (present && !sent) {
    c.imageAcquired = false; // nothing was drawn into it, and nothing will be
  } else if (present) {
    VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &c.rendered[c.imageIndex];
    info.swapchainCount = 1;
    info.pSwapchains = &c.swapchain;
    info.pImageIndices = &c.imageIndex;
    const VkResult result = vkQueuePresentKHR(c.queue, &info);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
      c.swapchainOutdated = true;
    else
      check(result, "vkQueuePresentKHR");
    c.imageAcquired = false;
  } else if (c.surface && c.presenting && windowSize() == glm::ivec2(0)) {
    SDL_Delay(10); // minimized: no image to wait for holds the frames back
  }
  nextFrame();
}

} // namespace gpu
