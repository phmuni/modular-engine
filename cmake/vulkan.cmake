# Vulkan: the headers, the loader's functions (volk), the memory allocator (VMA) and the GLSL compiler (glslang), all built
# into the engine. Windows and Linux get the driver from the system. macOS has none of its own: a game there carries
# KosmicKrisp, the Vulkan driver for Apple silicon (macOS 26 or newer), with the loader, both from LunarG's Vulkan SDK.

set(KEEP_VULKAN_VERSION "vulkan-sdk-1.4.370.0")
CPMAddPackage(NAME VulkanHeaders GITHUB_REPOSITORY KhronosGroup/Vulkan-Headers GIT_TAG ${KEEP_VULKAN_VERSION}
              DOWNLOAD_ONLY YES)
CPMAddPackage(NAME volk GITHUB_REPOSITORY zeux/volk GIT_TAG ${KEEP_VULKAN_VERSION} DOWNLOAD_ONLY YES)
CPMAddPackage(NAME VulkanMemoryAllocator GITHUB_REPOSITORY GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator
              GIT_TAG v3.5.0 DOWNLOAD_ONLY YES)
CPMAddPackage(
  NAME glslang
  GITHUB_REPOSITORY KhronosGroup/glslang
  GIT_TAG ${KEEP_VULKAN_VERSION}
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "ENABLE_OPT OFF"
    "ENABLE_HLSL OFF"
    "ENABLE_GLSLANG_BINARIES OFF"
    "GLSLANG_TESTS OFF"
    "GLSLANG_ENABLE_INSTALL OFF"
)

add_library(volk_static STATIC "${volk_SOURCE_DIR}/volk.c" "${ENGINE_DIR}/cmake/vma.cpp")
target_compile_definitions(volk_static PUBLIC VK_NO_PROTOTYPES)
target_include_directories(volk_static SYSTEM PUBLIC "${VulkanHeaders_SOURCE_DIR}/include" "${volk_SOURCE_DIR}"
                           "${VulkanMemoryAllocator_SOURCE_DIR}/include")
if(MSVC)
  target_compile_options(volk_static PRIVATE /w)
else()
  target_compile_options(volk_static PRIVATE -w "$<$<CONFIG:Debug>:-O2>")
  target_link_libraries(volk_static PUBLIC ${CMAKE_DL_LIBS})
endif()

# --- The driver a macOS game carries ---
# KEEP_VULKAN_SDK: the SDK's macOS folder. Looked for in VULKAN_SDK, in ~/VulkanSDK, where its installer puts it, and
# where this checkout's own build (build/) found it, for a game built against the checkout.
if(APPLE)
  if(NOT KEEP_VULKAN_SDK)
    file(GLOB KEEP_VULKAN_SDKS "$ENV{HOME}/VulkanSDK/*/macOS")
    list(SORT KEEP_VULKAN_SDKS COMPARE NATURAL ORDER DESCENDING)
    if(EXISTS "${ENGINE_DIR}/build/CMakeCache.txt")
      load_cache("${ENGINE_DIR}/build" READ_WITH_PREFIX KEEP_CHECKOUT_ KEEP_VULKAN_SDK)
    endif()
    foreach(folder "$ENV{VULKAN_SDK}" ${KEEP_VULKAN_SDKS} "${KEEP_CHECKOUT_KEEP_VULKAN_SDK}")
      if(folder AND EXISTS "${folder}/lib/libvulkan_kosmickrisp.dylib")
        set(KEEP_VULKAN_SDK "${folder}" CACHE PATH "The macOS folder of LunarG's Vulkan SDK" FORCE)
        break()
      endif()
    endforeach()
  endif()
  if(NOT EXISTS "${KEEP_VULKAN_SDK}/lib/libvulkan_kosmickrisp.dylib")
    message(FATAL_ERROR "The Vulkan driver for macOS (KosmicKrisp) was not found. Install LunarG's Vulkan SDK 1.4.370 or "
                        "newer (https://vulkan.lunarg.com), or pass -DKEEP_VULKAN_SDK=<its macOS folder>.")
  endif()
  get_filename_component(KEEP_VULKAN_LOADER "${KEEP_VULKAN_SDK}/lib/libvulkan.1.dylib" REALPATH)
  # For keep_add_game, which runs in the scope of the game that calls it
  set(KEEP_VULKAN_LOADER "${KEEP_VULKAN_LOADER}" CACHE INTERNAL "The Vulkan loader games carry")
  set(KEEP_VULKAN_DRIVER "${KEEP_VULKAN_SDK}/lib/libvulkan_kosmickrisp.dylib" CACHE INTERNAL "The driver games carry")
endif()

# Copies the loader, the driver and its manifest into <the program's folder>/vulkan (macOS; nothing elsewhere)
function(keep_copy_vulkan target)
  if(APPLE)
    set(folder "$<TARGET_FILE_DIR:${target}>/vulkan")
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${folder}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${KEEP_VULKAN_LOADER}" "${folder}/libvulkan.1.dylib"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${KEEP_VULKAN_DRIVER}" "${folder}/libvulkan_kosmickrisp.dylib"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${KEEP_ROOT}/cmake/kosmickrisp_icd.json" "${folder}/driver.json")
  endif()
endfunction()

# For --validation on macOS, where the layer stays in the SDK: a manifest that says where, in <the program's
# folder>/vulkan/layers. Not in a program for players, who have neither the option nor the SDK.
if(APPLE AND EXISTS "${KEEP_VULKAN_SDK}/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json")
  file(READ "${KEEP_VULKAN_SDK}/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json" manifest)
  string(REGEX REPLACE "\"library_path\": \"[^\"]*/([^\"/]*)\"" "\"library_path\": \"${KEEP_VULKAN_SDK}/lib/\\1\""
         manifest "${manifest}")
  set(KEEP_VALIDATION_LAYER "${CMAKE_BINARY_DIR}/VkLayer_khronos_validation.json" CACHE INTERNAL "The layer's manifest")
  file(WRITE "${KEEP_VALIDATION_LAYER}" "${manifest}")
endif()

function(keep_copy_validation_layer target)
  if(APPLE AND KEEP_VALIDATION_LAYER)
    set(folder "$<TARGET_FILE_DIR:${target}>/vulkan/layers")
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${folder}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${KEEP_VALIDATION_LAYER}" "${folder}")
  endif()
endfunction()
