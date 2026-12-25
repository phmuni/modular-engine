// The Vulkan device, and how frames are recorded and sent to it

#include "foundation/logger.h"
#include "gpu/context.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace gpu {

Context *g_context = nullptr;

namespace {

std::string g_startError;
std::atomic<int> g_validationMessages{0};
std::atomic<Failure> g_failure{Failure::None}; // pipelines are made on other threads
SDL_SharedObject *g_library = nullptr;

bool fail(const std::string &reason) {
  g_startError = reason;
  LOG_E("[GPU] %s", reason.c_str());
  return false;
}

VkBool32 VKAPI_PTR onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                             const VkDebugUtilsMessengerCallbackDataEXT *data, void *) {
  // On purpose, and allowed: a pass that keeps only the depth of a shader that also gives colors
  if (data->pMessageIdName && std::strstr(data->pMessageIdName, "ShaderOutputNotConsumed"))
    return VK_FALSE;
  constexpr int kShown = 50; // the same mistake every frame would bury the rest of the log
  const int count = ++g_validationMessages;
  if (count <= kShown)
    LOG_E("[Vulkan] %s", data->pMessage);
  if (count == kShown)
    LOG_E("[Vulkan] Further validation messages are only counted");
  return VK_FALSE;
}

// --- The library ---

// macOS has no Vulkan of its own: a game carries the loader and the driver in vulkan/, next to its program
const std::string &carriedLibrary() {
  static const std::string path = [] {
#ifdef __APPLE__
    const char *base = SDL_GetBasePath();
    const std::string folder = std::string(base ? base : "") + "vulkan/";
    if (SDL_GetPathInfo((folder + "libvulkan.1.dylib").c_str(), nullptr)) {
      setenv("VK_DRIVER_FILES", (folder + "driver.json").c_str(), 0); // a developer's own choice stays
      return folder + "libvulkan.1.dylib";
    }
#endif
    return std::string();
  }();
  return path;
}

bool loadLibrary() {
  if (g_library)
    return true;
#if defined(_WIN32)
  const char *systemName = "vulkan-1.dll";
#elif defined(__APPLE__)
  const char *systemName = "libvulkan.1.dylib";
#else
  const char *systemName = "libvulkan.so.1";
#endif
  g_library = SDL_LoadObject(libraryPath() ? libraryPath() : systemName);
  if (!g_library)
    return false;
  const auto getProcAddress =
      reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(g_library, "vkGetInstanceProcAddr"));
  if (!getProcAddress)
    return false;
  volkInitializeCustom(getProcAddress);
  return true;
}

// --- The instance ---

bool hasLayer(const char *name) {
  uint32_t count = 0;
  vkEnumerateInstanceLayerProperties(&count, nullptr);
  std::vector<VkLayerProperties> layers(count);
  vkEnumerateInstanceLayerProperties(&count, layers.data());
  return std::any_of(layers.begin(), layers.end(),
                     [&](const VkLayerProperties &layer) { return std::strcmp(layer.layerName, name) == 0; });
}

bool hasInstanceExtension(const char *name) {
  uint32_t count = 0;
  vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> extensions(count);
  vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
  return std::any_of(extensions.begin(), extensions.end(), [&](const VkExtensionProperties &extension) {
    return std::strcmp(extension.extensionName, name) == 0;
  });
}

bool createInstance(const StartOptions &options) {
  Context &c = context();
  uint32_t version = 0;
  if (!vkEnumerateInstanceVersion || vkEnumerateInstanceVersion(&version) != VK_SUCCESS || version < VK_API_VERSION_1_3)
    return fail("The Vulkan installed on this computer is older than 1.3: update the graphics driver");

  VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  application.pEngineName = "Keep";
  application.apiVersion = VK_API_VERSION_1_3;
  std::vector<const char *> extensions, layers;
  if (options.window) {
    Uint32 count = 0;
    const char *const *names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names)
      return fail(std::string("The window cannot show what Vulkan draws: ") + SDL_GetError());
    extensions.assign(names, names + count);
  }
  c.labels = hasInstanceExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  if (c.labels)
    extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &application;
  const VkValidationFeatureEnableEXT synchronization = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
  VkValidationFeaturesEXT validation{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
  validation.enabledValidationFeatureCount = 1;
  validation.pEnabledValidationFeatures = &synchronization;
  if (options.validation) {
#ifdef __APPLE__ // the layer stays in the SDK the engine was built with: its manifest is beside the program
    if (const char *base = SDL_GetBasePath())
      setenv("VK_LAYER_PATH", (std::string(base) + "vulkan/layers").c_str(), 0);
#endif
    const char *layer = "VK_LAYER_KHRONOS_validation";
    if (c.labels && hasLayer(layer)) {
      layers.push_back(layer);
      info.pNext = &validation;
    } else {
      LOG_W("[GPU] Vulkan's validation layer is not installed: nothing checks what is sent to the GPU");
    }
  }
  info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
  info.ppEnabledExtensionNames = extensions.data();
  info.enabledLayerCount = static_cast<uint32_t>(layers.size());
  info.ppEnabledLayerNames = layers.data();
  if (vkCreateInstance(&info, nullptr, &c.instance) != VK_SUCCESS)
    return fail("No graphics driver with Vulkan was found: install or update the graphics driver");
  volkLoadInstanceOnly(c.instance);

  if (!layers.empty()) {
    VkDebugUtilsMessengerCreateInfoEXT messenger{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    messenger.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    messenger.pfnUserCallback = onMessage;
    vkCreateDebugUtilsMessengerEXT(c.instance, &messenger, nullptr, &c.messenger);
  }
  return true;
}

// --- The device ---

// The features the engine is written against: a driver without one of them is not used
struct Features {
  VkPhysicalDeviceFeatures2 base{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
  VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};

  Features() {
    base.pNext = &v11;
    v11.pNext = &v12;
    v12.pNext = &v13;
  }
  Features(const Features &) = delete;
  Features &operator=(const Features &) = delete;

  struct Required {
    const char *name;
    VkBool32 *value;
  };
  std::vector<Required> required() {
    return {{"imageCubeArray", &base.features.imageCubeArray},
            {"independentBlend", &base.features.independentBlend},
            {"multiDrawIndirect", &base.features.multiDrawIndirect},
            {"drawIndirectFirstInstance", &base.features.drawIndirectFirstInstance},
            {"shaderSampledImageArrayDynamicIndexing", &base.features.shaderSampledImageArrayDynamicIndexing},
            {"shaderStorageImageArrayDynamicIndexing", &base.features.shaderStorageImageArrayDynamicIndexing},
            {"shaderStorageImageReadWithoutFormat", &base.features.shaderStorageImageReadWithoutFormat},
            {"shaderStorageImageWriteWithoutFormat", &base.features.shaderStorageImageWriteWithoutFormat},
            {"shaderDrawParameters", &v11.shaderDrawParameters},
            {"runtimeDescriptorArray", &v12.runtimeDescriptorArray},
            {"shaderSampledImageArrayNonUniformIndexing", &v12.shaderSampledImageArrayNonUniformIndexing},
            {"descriptorBindingPartiallyBound", &v12.descriptorBindingPartiallyBound},
            {"descriptorBindingSampledImageUpdateAfterBind", &v12.descriptorBindingSampledImageUpdateAfterBind},
            {"descriptorBindingStorageImageUpdateAfterBind", &v12.descriptorBindingStorageImageUpdateAfterBind},
            {"bufferDeviceAddress", &v12.bufferDeviceAddress},
            {"scalarBlockLayout", &v12.scalarBlockLayout},
            {"timelineSemaphore", &v12.timelineSemaphore},
            {"hostQueryReset", &v12.hostQueryReset},
            {"synchronization2", &v13.synchronization2},
            {"dynamicRendering", &v13.dynamicRendering},
            {"maintenance4", &v13.maintenance4},
            {"shaderDemoteToHelperInvocation", &v13.shaderDemoteToHelperInvocation}};
  }
};

bool hasSwapchain(VkPhysicalDevice device) {
  uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> extensions(count);
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
  return std::any_of(extensions.begin(), extensions.end(), [](const VkExtensionProperties &extension) {
    return std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
  });
}

std::vector<VkQueueFamilyProperties> queueFamiliesOf(VkPhysicalDevice device) {
  uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
  return families;
}

// The first queue family that draws, computes and shows in the window; -1 without one
int queueFamilyOf(VkPhysicalDevice device) {
  const std::vector<VkQueueFamilyProperties> families = queueFamiliesOf(device);
  for (uint32_t i = 0; i < families.size(); ++i) {
    constexpr VkQueueFlags kNeeded = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    VkBool32 shows = VK_TRUE;
    if (context().surface)
      vkGetPhysicalDeviceSurfaceSupportKHR(device, i, context().surface, &shows);
    if ((families[i].queueFlags & kNeeded) == kNeeded && shows)
      return static_cast<int>(i);
  }
  return -1;
}

// What `device` lacks, empty when it can run the engine
std::string missingFrom(VkPhysicalDevice device) {
  VkPhysicalDeviceProperties properties;
  vkGetPhysicalDeviceProperties(device, &properties);
  if (properties.apiVersion < VK_API_VERSION_1_3)
    return "Vulkan 1.3";
  Features features;
  vkGetPhysicalDeviceFeatures2(device, &features.base);
  for (const Features::Required &feature : features.required())
    if (!*feature.value)
      return feature.name;
  if (context().surface && !hasSwapchain(device))
    return "a way to show images in a window";
  if (queueFamilyOf(device) < 0)
    return "a queue that draws and computes";
  return {};
}

int preferenceFor(VkPhysicalDeviceType type) {
  switch (type) {
  case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
    return 4;
  case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
    return 3;
  case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
    return 2;
  case VK_PHYSICAL_DEVICE_TYPE_CPU:
    return 1;
  default:
    return 0;
  }
}

bool chooseDevice() {
  Context &c = context();
  uint32_t count = 0;
  vkEnumeratePhysicalDevices(c.instance, &count, nullptr);
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(c.instance, &count, devices.data());
  std::string reasons;
  int best = -1;
  for (VkPhysicalDevice device : devices) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(device, &properties);
    const std::string missing = missingFrom(device);
    if (!missing.empty()) {
      reasons += std::string("\n  ") + properties.deviceName + " lacks " + missing;
      continue;
    }
    if (preferenceFor(properties.deviceType) > best) {
      best = preferenceFor(properties.deviceType);
      c.physical = device;
    }
  }
  if (!c.physical)
    return fail("No graphics card here can run the engine, which needs a driver with Vulkan 1.3" + reasons);
  c.queueFamily = static_cast<uint32_t>(queueFamilyOf(c.physical));
  return true;
}

void readLimits() {
  Context &c = context();
  VkPhysicalDeviceVulkan12Properties v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  properties.pNext = &v12;
  vkGetPhysicalDeviceProperties2(c.physical, &properties);
  const VkPhysicalDeviceLimits &limits = properties.properties.limits;
  c.limits.device = properties.properties.deviceName;
  c.limits.driver = std::string(v12.driverName) + " " + v12.driverInfo;
  c.limits.maxTextureSize = static_cast<int>(limits.maxImageDimension2D);
  c.limits.sampleCounts =
      static_cast<int>(limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts & 0xF);
  c.nanosecondsPerTick = queueFamiliesOf(c.physical)[c.queueFamily].timestampValidBits ? limits.timestampPeriod : 0.0f;
}

bool createDevice() {
  Context &c = context();
  readLimits();
  Features available;
  vkGetPhysicalDeviceFeatures2(c.physical, &available.base);
  Features enabled;
  for (const Features::Required &feature : enabled.required())
    *feature.value = VK_TRUE;
  enabled.base.features.samplerAnisotropy = available.base.features.samplerAnisotropy;
  enabled.base.features.textureCompressionBC = available.base.features.textureCompressionBC;
  enabled.v12.shaderFloat16 = available.v12.shaderFloat16;
  c.limits.compressedTextures = available.base.features.textureCompressionBC;
  c.limits.halfFloats = available.v12.shaderFloat16;
  if (available.base.features.samplerAnisotropy) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(c.physical, &properties);
    c.limits.maxAnisotropy = properties.limits.maxSamplerAnisotropy;
  }

  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue.queueFamilyIndex = c.queueFamily;
  queue.queueCount = 1;
  queue.pQueuePriorities = &priority;
  const char *swapchain = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  info.pNext = &enabled.base;
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &queue;
  info.enabledExtensionCount = c.surface ? 1 : 0;
  info.ppEnabledExtensionNames = &swapchain;
  if (!check(vkCreateDevice(c.physical, &info, nullptr, &c.device), "vkCreateDevice"))
    return fail("The graphics driver could not be started");
  volkLoadDevice(c.device);
  vkGetDeviceQueue(c.device, c.queueFamily, 0, &c.queue);

  VmaVulkanFunctions functions{};
  functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
  functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
  VmaAllocatorCreateInfo allocator{};
  allocator.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
  allocator.physicalDevice = c.physical;
  allocator.device = c.device;
  allocator.instance = c.instance;
  allocator.vulkanApiVersion = VK_API_VERSION_1_3;
  allocator.pVulkanFunctions = &functions;
  if (!check(vmaCreateAllocator(&allocator, &c.allocator), "vmaCreateAllocator"))
    return fail("The graphics driver could not be started");
  return true;
}

// --- Frames ---

VkCommandBuffer nextCommandBuffer() {
  Context &c = context();
  Frame &frame = c.frame();
  if (frame.used == frame.commandBuffers.size()) {
    VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    info.commandPool = frame.pool;
    info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    info.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    if (!check(vkAllocateCommandBuffers(c.device, &info, &commands), "vkAllocateCommandBuffers")) {
      setFailure(Failure::OutOfMemory);
      throw std::runtime_error(describe(failure())); // there is nothing to record into
    }
    frame.commandBuffers.push_back(commands);
  }
  VkCommandBuffer commands = frame.commandBuffers[frame.used++];
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
  return commands;
}

void beginRecording() {
  Context &c = context();
  c.early = nextCommandBuffer();
  c.commands = nextCommandBuffer();
  for (VkPipelineBindPoint point : {VK_PIPELINE_BIND_POINT_GRAPHICS, VK_PIPELINE_BIND_POINT_COMPUTE})
    vkCmdBindDescriptorSets(c.commands, point, c.pipelineLayout, 0, 1, &c.frame().table, 0, nullptr);
}

// Takes the times of the frame's marks; the GPU must be done with it
void collectMarks(Frame &frame) {
  Context &c = context();
  if (frame.markCount == 0)
    return;
  std::vector<uint64_t> ticks(frame.markCount);
  if (vkGetQueryPoolResults(c.device, frame.marks, 0, frame.markCount, ticks.size() * sizeof(uint64_t), ticks.data(),
                            sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
    return;
  for (uint32_t i = 0; i < frame.markCount; ++i) {
    const uint32_t mark = frame.firstMark + i;
    c.markTimes[mark % c.markTimes.size()] = {mark, static_cast<double>(ticks[i]) * c.nanosecondsPerTick * 1e-6};
  }
}

// The frame's turn again, now that the GPU is done with its last one
void beginFrame() {
  Context &c = context();
  Frame &frame = c.frame();
  waitFor(frame.work);
  runDeletions();
  collectMarks(frame);
  vkResetQueryPool(c.device, frame.marks, 0, kMarksPerFrame);
  frame.firstMark = c.nextMark;
  frame.markCount = 0;
  recycleMemory(frame);
  check(vkResetCommandPool(c.device, frame.pool, 0), "vkResetCommandPool");
  frame.used = 0;
  applyTableWrites(frame);
  beginRecording();
}

bool createFrames() {
  Context &c = context();
  VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
  type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
  VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  semaphore.pNext = &type;
  if (!check(vkCreateSemaphore(c.device, &semaphore, nullptr, &c.done), "vkCreateSemaphore"))
    return false;
  semaphore.pNext = nullptr;
  for (Frame &frame : c.frames) {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool.queueFamilyIndex = c.queueFamily;
    VkQueryPoolCreateInfo marks{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    marks.queryType = VK_QUERY_TYPE_TIMESTAMP;
    marks.queryCount = kMarksPerFrame;
    if (!check(vkCreateCommandPool(c.device, &pool, nullptr, &frame.pool), "vkCreateCommandPool") ||
        !check(vkCreateSemaphore(c.device, &semaphore, nullptr, &frame.acquired), "vkCreateSemaphore") ||
        !check(vkCreateQueryPool(c.device, &marks, nullptr, &frame.marks), "vkCreateQueryPool"))
      return false;
  }
  return true;
}

} // namespace

// --- Shared with the other files ---

bool check(VkResult result, const char *what) {
  if (result >= VK_SUCCESS)
    return true;
  if (result == VK_ERROR_DEVICE_LOST)
    setFailure(Failure::Lost);
  LOG_E("[GPU] %s failed (%s)", what,
        result == VK_ERROR_DEVICE_LOST            ? "the GPU stopped answering"
        : result == VK_ERROR_OUT_OF_DEVICE_MEMORY ? "out of the GPU's memory"
        : result == VK_ERROR_OUT_OF_HOST_MEMORY   ? "out of memory"
                                                  : ("VkResult " + std::to_string(result)).c_str());
  return false;
}

void setFailure(Failure failure) {
  Failure none = Failure::None;
  g_failure.compare_exchange_strong(none, failure);
}

void setName(VkObjectType type, uint64_t handle, const std::string &name) {
  Context &c = context();
  if (!c.labels || name.empty())
    return;
  VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
  info.objectType = type;
  info.objectHandle = handle;
  info.pObjectName = name.c_str();
  vkSetDebugUtilsObjectNameEXT(c.device, &info);
}

void whenDone(std::function<void()> action) { context().deletions.emplace_back(recorded(), std::move(action)); }

void runDeletions(bool all) {
  Context &c = context();
  while (!c.deletions.empty() && (all || isDone(c.deletions.front().first))) {
    const std::function<void()> action = std::move(c.deletions.front().second);
    c.deletions.pop_front();
    action();
  }
}

bool outsidePass(const char *what) {
  if (!context().pass.active)
    return true;
  LOG_E("[GPU] %s inside a pass: end it first", what);
  return false;
}

void waitFor(uint64_t work) {
  Context &c = context();
  work = std::min(work, c.submitted); // (what a failure kept from being sent is never done)
  if (work == 0)
    return;
  VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
  info.semaphoreCount = 1;
  info.pSemaphores = &c.done;
  info.pValues = &work;
  check(vkWaitSemaphores(c.device, &info, UINT64_MAX), "vkWaitSemaphores");
}

bool submit(bool present) {
  Context &c = context();
  const bool early = check(vkEndCommandBuffer(c.early), "vkEndCommandBuffer");
  if (!check(vkEndCommandBuffer(c.commands), "vkEndCommandBuffer") || !early)
    setFailure(Failure::OutOfMemory); // the only other reason there is
  if (failure() != Failure::None)
    return false;

  std::array<VkCommandBufferSubmitInfo, 2> commands{};
  commands[0].sType = commands[1].sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
  commands[0].commandBuffer = c.early;
  commands[1].commandBuffer = c.commands;
  VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  wait.semaphore = c.frame().acquired;
  wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  std::array<VkSemaphoreSubmitInfo, 2> signals{};
  signals[0].sType = signals[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  signals[0].semaphore = c.done;
  signals[0].value = c.submitted + 1;
  signals[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  if (present) {
    signals[1].semaphore = c.rendered[c.imageIndex];
    signals[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  }
  VkSubmitInfo2 info{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  info.commandBufferInfoCount = static_cast<uint32_t>(commands.size());
  info.pCommandBufferInfos = commands.data();
  info.waitSemaphoreInfoCount = c.waitsForImage ? 1 : 0;
  info.pWaitSemaphoreInfos = &wait;
  info.signalSemaphoreInfoCount = present ? 2 : 1;
  info.pSignalSemaphoreInfos = signals.data();
  const VkResult sent =
      c.simulated == Failure::Lost ? VK_ERROR_DEVICE_LOST : vkQueueSubmit2(c.queue, 1, &info, VK_NULL_HANDLE);
  if (!check(sent, "vkQueueSubmit2")) {
    setFailure(Failure::OutOfMemory); // unless it is lost: what waits for this work would wait for good
    return false;
  }
  c.waitsForImage = false;
  c.frame().work = ++c.submitted;
  return true;
}

// --- The public functions ---

const char *libraryPath() { return carriedLibrary().empty() ? nullptr : carriedLibrary().c_str(); }

bool running() { return g_context != nullptr; }
const std::string &startError() { return g_startError; }

Failure failure() { return g_failure; }

const char *describe(Failure failure) {
  switch (failure) {
  case Failure::Lost:
    return "The graphics card stopped answering. Its driver may have been updated or restarted, or a frame was too "
           "much for it";
  case Failure::OutOfMemory:
    return "There is no memory left to draw with. Closing other programs or lowering the graphics settings may help";
  case Failure::None:
    break;
  }
  return "";
}

void simulateFailure(Failure failure) { context().simulated = failure; }

const Limits &limits() { return context().limits; }

int samplesFor(int wanted, int counts) {
  int most = 1;
  for (int count = 1; count <= 8; count *= 2)
    if (counts & count) {
      most = count;
      if (count >= wanted)
        break;
    }
  return most;
}

bool validating() { return running() && context().messenger; }
int validationMessages() { return g_validationMessages; }

bool start(const StartOptions &options) {
  if (running())
    return true;
  g_startError.clear();
  g_validationMessages = 0;
  g_failure = Failure::None;
  if (!loadLibrary())
    return fail("Vulkan is not installed on this computer: install or update the graphics driver");
  g_context = new Context;
  Context &c = context();
  c.window = options.window;
  c.vsync = options.vsync;
  c.offscreenSize = glm::max(options.size, glm::ivec2(1));
  bool started = createInstance(options);
  if (started && c.window && !SDL_Vulkan_CreateSurface(c.window, c.instance, nullptr, &c.surface))
    started = fail(std::string("The window cannot show what Vulkan draws: ") + SDL_GetError());
  started = started && chooseDevice() && createDevice();
  if (started && !(createFrames() && startTextures() && startPipelines() && startSwapchain()))
    started = fail("The graphics driver could not be started");
  if (!started) {
    shutdown();
    return false;
  }
  beginFrame();
  fillPlaceNone();
  LOG_I("[GPU] %s, %s", c.limits.device.c_str(), c.limits.driver.c_str());
  return true;
}

void shutdown() {
  if (!running())
    return;
  Context &c = context();
  if (c.device) {
    vkDeviceWaitIdle(c.device);
    stopPipelines();
    stopSwapchain();
    runDeletions(true);
    stopTextures();
    stopMemory();
    for (Frame &frame : c.frames) {
      vkDestroyCommandPool(c.device, frame.pool, nullptr);
      vkDestroySemaphore(c.device, frame.acquired, nullptr);
      vkDestroyQueryPool(c.device, frame.marks, nullptr);
    }
    vkDestroySemaphore(c.device, c.done, nullptr);
    if (c.allocator)
      vmaDestroyAllocator(c.allocator);
    vkDestroyDevice(c.device, nullptr);
  }
  if (c.instance) {
    if (c.surface)
      SDL_Vulkan_DestroySurface(c.instance, c.surface, nullptr);
    if (c.messenger)
      vkDestroyDebugUtilsMessengerEXT(c.instance, c.messenger, nullptr);
    vkDestroyInstance(c.instance, nullptr);
  }
  delete g_context;
  g_context = nullptr;
}

void finish() {
  if (!outsidePass("finish()"))
    return;
  Context &c = context();
  submit(false);
  waitFor(c.submitted);
  runDeletions();
  collectMarks(c.frame());
  beginRecording(); // the frame goes on, with the memory it has given out still in place
}

uint64_t recorded() { return context().submitted + 1; }

bool isDone(uint64_t work) {
  Context &c = context();
  uint64_t value = 0;
  return check(vkGetSemaphoreCounterValue(c.device, c.done, &value), "vkGetSemaphoreCounterValue") && value >= work;
}

// --- Timing and captures ---

uint32_t markTime() {
  Context &c = context();
  Frame &frame = c.frame();
  if (c.nanosecondsPerTick == 0.0f || !outsidePass("markTime()"))
    return 0;
  if (frame.markCount > 0 && !c.workedSinceMark)
    return c.nextMark - 1; // the same moment
  if (frame.markCount == kMarksPerFrame)
    return 0;
  vkCmdWriteTimestamp2(c.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, frame.marks, frame.markCount++);
  c.workedSinceMark = false;
  return c.nextMark++;
}

double millisecondsBetween(uint32_t first, uint32_t second) {
  const Context &c = context();
  const auto &from = c.markTimes[first % c.markTimes.size()];
  const auto &to = c.markTimes[second % c.markTimes.size()];
  if (first == 0 || second == 0 || from.first != first || to.first != second)
    return -1.0;
  return std::max(0.0, to.second - from.second);
}

void beginLabel(const char *name) {
  if (!context().labels)
    return;
  VkDebugUtilsLabelEXT label{VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};
  label.pLabelName = name;
  vkCmdBeginDebugUtilsLabelEXT(context().commands, &label);
}

void endLabel() {
  if (context().labels)
    vkCmdEndDebugUtilsLabelEXT(context().commands);
}

// Called by endFrame (swapchain.cpp) once the frame was sent
void nextFrame() {
  Context &c = context();
  c.frameIndex = (c.frameIndex + 1) % kFramesInFlight;
  beginFrame();
}

} // namespace gpu
