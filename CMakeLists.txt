cmake_minimum_required(VERSION 3.19)
project(Keep C CXX)

# Built on its own, this also builds the examples (bin/engine). A game includes it with add_subdirectory (or
# FetchContent) and gets the keep library and keep_add_game(); see templates/cpp.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(KEEP_TOP_LEVEL ON)
else()
  set(KEEP_TOP_LEVEL OFF)
endif()
option(KEEP_BUILD_EXAMPLES "Build the example apps (bin/engine)" ${KEEP_TOP_LEVEL})
option(KEEP_BUILD_TOOLS "Build the Lua runner (bin/runner) and the project launcher (bin/launcher)"
       ${KEEP_TOP_LEVEL})
# Off in a game built for players (the launcher's Export): no editor, debug keys or command line options (developerTools.h)
option(KEEP_DEVELOPER_TOOLS "Keep the editor (F2), the debug keys and the command line options in games" ON)
option(KEEP_BUILD_TESTS "Build bin/engine_tests, the behavior tests of the game API (see tests/ and tools/run_tests.py)" OFF)
option(KEEP_WARNINGS_AS_ERRORS "Fail the build on a compiler warning in the engine's own code (CI does)" OFF)
set(ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
# Where this checkout's own programs (bin/engine, bin/runner, bin/launcher) are built; tools/package_engine.py points it
# elsewhere so packaging does not disturb the development build
set(KEEP_BIN_DIR "${ENGINE_DIR}/bin" CACHE PATH "Where the engine's own programs are built")
# Also for keep_add_game, which runs in the scope of the game that calls it
set(KEEP_ROOT "${ENGINE_DIR}" CACHE INTERNAL "Keep checkout")

set(CMAKE_WARN_DEPRECATED OFF CACHE BOOL "" FORCE)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Build Type ---
# Release by default; pass -DCMAKE_BUILD_TYPE=Debug for debugging
if(KEEP_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build." FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")

if(CMAKE_BUILD_TYPE STREQUAL "Release")
  if(MSVC)
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /O2")
  else()
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3")
  endif()
endif()

# --- No paths of this computer in the programs ---
# __FILE__ (the log's, the asserts of the libraries) is the source's whole path, with the name of who built it: kept
# relative to the engine or to the game's project, and to ~ for what is elsewhere. For the libraries below too, and for
# games (keep_add_game).
if(WIN32)
  set(KEEP_HOME_DIR "$ENV{USERPROFILE}")
else()
  set(KEEP_HOME_DIR "$ENV{HOME}")
endif()
set(KEEP_PATH_OPTIONS "")
if(MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  foreach(folder "${KEEP_HOME_DIR}" "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}" "${ENGINE_DIR}")
    if(folder)
      file(TO_NATIVE_PATH "${folder}" folder)
      list(APPEND KEEP_PATH_OPTIONS "/d1trimfile:${folder}")
    endif()
  endforeach()
else()
  if(MSVC) # clang-cl
    set(to_clang "/clang:")
  endif()
  if(KEEP_HOME_DIR)
    file(TO_CMAKE_PATH "${KEEP_HOME_DIR}" home)
    list(APPEND KEEP_PATH_OPTIONS "${to_clang}-fmacro-prefix-map=${home}/=~/")
  endif()
  list(APPEND KEEP_PATH_OPTIONS "${to_clang}-fmacro-prefix-map=${CMAKE_BINARY_DIR}/=build/"
       "${to_clang}-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=" "${to_clang}-fmacro-prefix-map=${ENGINE_DIR}/=")
  list(REMOVE_DUPLICATES KEEP_PATH_OPTIONS)
endif()
set(KEEP_PATH_OPTIONS "${KEEP_PATH_OPTIONS}" CACHE INTERNAL "Keep this computer's paths out of the programs")
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:${KEEP_PATH_OPTIONS}>")

# --- CPM ---
include("${ENGINE_DIR}/cmake/CPM.cmake")

CPMAddPackage(
  NAME SDL
  GITHUB_REPOSITORY libsdl-org/SDL
  GIT_TAG release-3.2.14
  OPTIONS "SDL_OPENGL OFF" "SDL_OPENGLES OFF" # the engine draws with Vulkan only
)

# --- Sanitizers ---
# Address in everything built from here on, the libraries too: a container one of them grew and the engine reads must be
# known to both. Not SDL, above: a shared library, which Clang on Linux links without the sanitizer's functions.
# Undefined behavior only in the engine's own code (KEEP_WARNING_OPTIONS' sources, below).
option(KEEP_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer (Clang and GCC; see tests/)" OFF)
if(KEEP_SANITIZERS)
  if(MSVC)
    message(FATAL_ERROR "KEEP_SANITIZERS needs Clang or GCC on macOS or Linux")
  endif()
  add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

CPMAddPackage("gh:g-truc/glm#1.0.3")
CPMAddPackage(
  NAME nlohmann_json
  GITHUB_REPOSITORY nlohmann/json
  VERSION 3.11.3
  OPTIONS "JSON_BuildTests OFF"
)
# Game UI: RmlUi (HTML/CSS-like documents) with FreeType for fonts, both built as static libraries.
# FreeType comes first so RmlUi finds its Freetype::Freetype target instead of a system copy.
CPMAddPackage(
  NAME freetype
  GITHUB_REPOSITORY freetype/freetype
  GIT_TAG VER-2-14-3
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "FT_DISABLE_ZLIB ON"
    "FT_DISABLE_BZIP2 ON"
    "FT_DISABLE_PNG ON"
    "FT_DISABLE_HARFBUZZ ON"
    "FT_DISABLE_BROTLI ON"
)
if(TARGET freetype AND NOT TARGET Freetype::Freetype)
  add_library(Freetype::Freetype ALIAS freetype)
endif()
CPMAddPackage(
  NAME RmlUi
  GITHUB_REPOSITORY mikke89/RmlUi
  GIT_TAG 6.3
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "RMLUI_SAMPLES OFF"
    "BUILD_TESTING OFF"
    "RMLUI_FONT_ENGINE freetype"
)
# Editor gizmos (move/rotate/scale handles) for Dear ImGui; only ImGuizmo.cpp is compiled, against external/imgui.
# Pinned to a commit: the tagged releases predate ImGui 1.92.
CPMAddPackage(
  NAME ImGuizmo
  GITHUB_REPOSITORY CedricGuillemet/ImGuizmo
  GIT_TAG 105e4fde45e4e74aae8973d98750820ef7aca7e2
  DOWNLOAD_ONLY YES
)
# Physics: Jolt (rigid bodies, characters), built as a static library without its samples and tests
CPMAddPackage(
  NAME JoltPhysics
  GITHUB_REPOSITORY jrouwe/JoltPhysics
  GIT_TAG v5.6.0
  SOURCE_SUBDIR Build
  OPTIONS
    "TARGET_UNIT_TESTS OFF"
    "TARGET_HELLO_WORLD OFF"
    "TARGET_PERFORMANCE_TEST OFF"
    "TARGET_SAMPLES OFF"
    "TARGET_VIEWER OFF"
    "ENABLE_ALL_WARNINGS OFF"
    "INTERPROCEDURAL_OPTIMIZATION OFF"
    # Jolt traps floating-point exceptions in its worker threads on MSVC builds: a debugging aid that turns a degenerate
    # case deep in the solver (an invalid operation whose result is discarded, as ragdoll constraints can produce) into
    # a crash of the whole game. The engine's other compilers never trapped them.
    "FLOATING_POINT_EXCEPTIONS_ENABLED OFF"
    "USE_STATIC_MSVC_RUNTIME_LIBRARY OFF"
    "OVERRIDE_CXX_FLAGS OFF"
    "DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF"
    "PROFILER_IN_DEBUG_AND_RELEASE OFF"
    "JPH_USE_DX12 OFF"
    "JPH_USE_VK OFF"
    "JPH_USE_MTL OFF"
)
# Optimized in every build type, like the particle update: an unoptimized physics step slows a Debug game down a lot
if(TARGET Jolt AND NOT MSVC)
  target_compile_options(Jolt PRIVATE "$<$<CONFIG:Debug>:-O2>")
endif()
# Jolt's own CMake builds it with /fp:fast under MSVC (not clang-cl); MSVC then turns rotations the wrong way
# (an angular velocity of +60 degrees/s integrates to -29 degrees in half a second). /fp:precise, the flag Jolt uses
# for its cross-platform deterministic build, overrides it (the later flag wins).
if(TARGET Jolt AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  target_compile_options(Jolt PRIVATE /fp:precise)
endif()
# Navigation meshes: Recast (builds one from triangles) and Detour (queries it), compiled below from their sources
CPMAddPackage(
  NAME recastnavigation
  GITHUB_REPOSITORY recastnavigation/recastnavigation
  GIT_TAG v1.6.0
  DOWNLOAD_ONLY YES
)
# Mesh simplification for the levels of detail (compiled below from its sources)
CPMAddPackage(
  NAME meshoptimizer
  GITHUB_REPOSITORY zeux/meshoptimizer
  GIT_TAG v1.3
  DOWNLOAD_ONLY YES
)
# FBX files, turned into .glb as the editor brings them in (compiled below from its one source)
CPMAddPackage(
  NAME ufbx
  GITHUB_REPOSITORY ufbx/ufbx
  GIT_TAG v0.25.0
  DOWNLOAD_ONLY YES
)
# Texture coordinates for lightmaps (compiled below from its one source)
CPMAddPackage(
  NAME xatlas
  GITHUB_REPOSITORY jpcy/xatlas
  GIT_TAG f700c7790aaa030e794b52ba7791a05c085faf0c
  DOWNLOAD_ONLY YES
)
# Scripting: Lua (compiled below from its sources, which have no CMake build of their own) and sol2, the header-only
# bridge between C++ and Lua
CPMAddPackage(
  NAME lua
  GITHUB_REPOSITORY lua/lua
  GIT_TAG v5.4.8
  DOWNLOAD_ONLY YES
)
CPMAddPackage(
  NAME sol2
  GITHUB_REPOSITORY ThePhD/sol2
  GIT_TAG v3.5.0
  DOWNLOAD_ONLY YES
)
# Audio: only the sources are used; miniaudio.c is compiled into the engine below
CPMAddPackage(
  NAME miniaudio
  GITHUB_REPOSITORY mackron/miniaudio
  GIT_TAG 0.11.26
  DOWNLOAD_ONLY YES
)

include("${ENGINE_DIR}/cmake/vulkan.cmake")

set(EXTERNAL_DIR "${ENGINE_DIR}/external")

# --- Source files ---
# The engine library is everything in src/; the examples (examples/) are built on top of it, like any game
file(GLOB_RECURSE SOURCE_FILES CONFIGURE_DEPENDS "${ENGINE_DIR}/src/*.cpp")
file(GLOB IMGUI_SOURCE "${EXTERNAL_DIR}/imgui/*.cpp")
list(FILTER IMGUI_SOURCE EXCLUDE REGEX "imgui_demo\\.cpp$")
set(MINIAUDIO_SOURCE "${miniaudio_SOURCE_DIR}/miniaudio.c")
set(IMGUIZMO_SOURCE "${ImGuizmo_SOURCE_DIR}/src/ImGuizmo.cpp")
# RmlUi's own SDL platform; what draws it is the engine's (src/systems/ui/uiRenderer.h)
set(RMLUI_PLATFORM_SOURCE "${RmlUi_SOURCE_DIR}/Backends/RmlUi_Platform_SDL.cpp")

# The file parsers (tinyobj, tinygltf, stb_image, stb_dxt), the texture conversion loops, the software occlusion
# rasterizer and the particle update are optimized in every build type: unoptimized, the parsers take seconds on a large
# model, and the rasterizer and particles (every glm operation a function call) slow a Debug frame down a lot. MSVC is
# left alone, since its Debug runtime checks (/RTC1) refuse to combine with /O2.
set_source_files_properties(
  "${ENGINE_DIR}/src/rendering/occlusionBuffer.cpp"
  "${ENGINE_DIR}/src/rendering/lightBaker.cpp"
  "${ENGINE_DIR}/src/rendering/farModelBaker.cpp"
  "${ENGINE_DIR}/src/rendering/resources/thirdPartyImpl.cpp"
  "${ENGINE_DIR}/src/rendering/resources/textureProcessing.cpp"
  "${ENGINE_DIR}/src/systems/render/particleSystem.cpp"
  PROPERTIES
  COMPILE_OPTIONS "$<$<AND:$<CONFIG:Debug>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-O2>")

# --- Warnings ---
# For the engine's own code only: not the third-party sources built into the library, and not a game that includes the
# engine. A struct initialized with its first fields only is used on purpose (the others have defaults). -Wshadow is
# Clang's alone: GCC's also reports constructor parameters named like the members they set.
set(KEEP_WARNING_OPTIONS "")
if(KEEP_TOP_LEVEL AND NOT MSVC)
  set(KEEP_WARNING_OPTIONS -Wall -Wextra -Wno-missing-field-initializers)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    list(APPEND KEEP_WARNING_OPTIONS -Wshadow)
  else()
    # GCC sees past the end of a small array in std::sort's branch for more than 16 elements, which it never takes
    list(APPEND KEEP_WARNING_OPTIONS -Wno-array-bounds)
  endif()
  if(KEEP_WARNINGS_AS_ERRORS)
    list(APPEND KEEP_WARNING_OPTIONS -Werror)
  endif()
  if(KEEP_SANITIZERS)
    # Stops at the first undefined behavior, so a test that has any fails. Without the check of an object's dynamic type
    # (vptr), which needs the type information Jolt is built without.
    list(APPEND KEEP_WARNING_OPTIONS -fsanitize=undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined)
  endif()
  set_property(SOURCE ${SOURCE_FILES} APPEND PROPERTY COMPILE_OPTIONS ${KEEP_WARNING_OPTIONS})
endif()

# --- Lua ---
# The library's sources: all but the stand-alone interpreter (lua.c), the one-file build (onelua.c) and the test
# hooks (ltests.c)
file(GLOB LUA_SOURCES "${lua_SOURCE_DIR}/*.c")
list(FILTER LUA_SOURCES EXCLUDE REGEX "/(lua|onelua|ltests|luac)\\.c$")
add_library(lua_static STATIC ${LUA_SOURCES})
target_include_directories(lua_static SYSTEM PUBLIC "${lua_SOURCE_DIR}")
# Lua as C raises an error with longjmp, over the C++ frames of the binding that got a wrong argument. With clang-cl that
# ended the game (0xC0000409) instead of reaching the script's pcall, so there Lua is built as C++ and throws exceptions.
# Not everywhere: an exception is far slower, and every coroutine's yield is one (0.1 us became 14 us on an M-series Mac).
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set(LUA_AS_CXX_DEFAULT ON)
else()
  set(LUA_AS_CXX_DEFAULT OFF)
endif()
option(KEEP_LUA_AS_CXX "Build Lua as C++, so that its errors are exceptions instead of longjmp" ${LUA_AS_CXX_DEFAULT})
if(KEEP_LUA_AS_CXX)
  set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
  # Public: sol2 has to include Lua's headers without extern "C"
  target_compile_definitions(lua_static PUBLIC SOL_USING_CXX_LUA=1)
endif()
if(UNIX)
  target_compile_definitions(lua_static PRIVATE LUA_USE_POSIX)
endif()
if(NOT MSVC)
  target_compile_options(lua_static PRIVATE "$<$<CONFIG:Debug>:-O2>") # scripts run at full speed in Debug too
endif()

# --- Recast and Detour ---
# Only the three libraries: Recast, Detour and DetourCrowd (not the demo, the tests or the debug utilities); the engine's .cpp files include their headers
# privately, so no game sees them
file(GLOB RECAST_SOURCES "${recastnavigation_SOURCE_DIR}/Recast/Source/*.cpp"
     "${recastnavigation_SOURCE_DIR}/Detour/Source/*.cpp" "${recastnavigation_SOURCE_DIR}/DetourCrowd/Source/*.cpp")
# A copy of DetourCrowd.cpp with two edits, for the engine's NavLinks. The crowd moves an agent over an off-mesh connection
# by itself; the engine does it instead, taking the agent out of the crowd as soon as it is on one:
# - the crowd's own crossing never ends, so its state is there to be seen even over a ladder with no length on the ground
#   (the crossing would last no time, begin and end in one update);
# - an agent added starts with no crossing: the one of the last agent in its place would move it.
set(DETOUR_CROWD_ORIGINAL "${recastnavigation_SOURCE_DIR}/DetourCrowd/Source/DetourCrowd.cpp")
set(DETOUR_CROWD_PATCHED "${CMAKE_BINARY_DIR}/recast/DetourCrowd.cpp")
file(READ "${DETOUR_CROWD_ORIGINAL}" DETOUR_CROWD_TEXT)
set(DETOUR_CROWD_TIME "anim->tmax = (dtVdist2D(anim->startPos, anim->endPos) / ag->params.maxSpeed) * 0.5f")
set(DETOUR_CROWD_ADD "ag->targetState = DT_CROWDAGENT_TARGET_NONE;\n\t\n\tag->active = true")
string(FIND "${DETOUR_CROWD_TEXT}" "${DETOUR_CROWD_TIME}" DETOUR_CROWD_TIME_AT)
string(FIND "${DETOUR_CROWD_TEXT}" "${DETOUR_CROWD_ADD}" DETOUR_CROWD_ADD_AT)
if(DETOUR_CROWD_TIME_AT EQUAL -1 OR DETOUR_CROWD_ADD_AT EQUAL -1)
  message(FATAL_ERROR "DetourCrowd.cpp is not the version the engine's patch (CMakeLists.txt) was written for; look at "
                      "dtCrowd::addAgent and the off-mesh part of dtCrowd::update and update the two edits")
endif()
string(REPLACE "${DETOUR_CROWD_TIME}" "anim->tmax = FLT_MAX" DETOUR_CROWD_TEXT "${DETOUR_CROWD_TEXT}")
string(REPLACE "${DETOUR_CROWD_ADD}" "${DETOUR_CROWD_ADD};\n\tm_agentAnims[idx].active = false" DETOUR_CROWD_TEXT
       "${DETOUR_CROWD_TEXT}")
set(DETOUR_CROWD_OLD "")
if(EXISTS "${DETOUR_CROWD_PATCHED}")
  file(READ "${DETOUR_CROWD_PATCHED}" DETOUR_CROWD_OLD)
endif()
if(NOT DETOUR_CROWD_OLD STREQUAL DETOUR_CROWD_TEXT) # not rewritten when unchanged, as above
  file(WRITE "${DETOUR_CROWD_PATCHED}" "${DETOUR_CROWD_TEXT}")
endif()
list(REMOVE_ITEM RECAST_SOURCES "${DETOUR_CROWD_ORIGINAL}")
list(APPEND RECAST_SOURCES "${DETOUR_CROWD_PATCHED}")
add_library(recast_static STATIC ${RECAST_SOURCES})
target_include_directories(recast_static SYSTEM PUBLIC "${recastnavigation_SOURCE_DIR}/Recast/Include"
                           "${recastnavigation_SOURCE_DIR}/Detour/Include"
                           "${recastnavigation_SOURCE_DIR}/DetourCrowd/Include")
if(MSVC)
  target_compile_options(recast_static PRIVATE /w) # their code, their warnings
else()
  target_compile_options(recast_static PRIVATE -w "$<$<CONFIG:Debug>:-O2>") # a map builds at full speed in Debug too
endif()

# --- meshoptimizer ---
# Only the library's sources (not the glTF tool, the demo or the tests); the engine's .cpp files include its header
# privately
file(GLOB MESHOPT_SOURCES "${meshoptimizer_SOURCE_DIR}/src/*.cpp")
add_library(meshoptimizer_static STATIC ${MESHOPT_SOURCES})
target_include_directories(meshoptimizer_static SYSTEM PUBLIC "${meshoptimizer_SOURCE_DIR}/src")
if(MSVC)
  target_compile_options(meshoptimizer_static PRIVATE /w)
else()
  # a mesh simplifies at full speed in Debug too
  target_compile_options(meshoptimizer_static PRIVATE -w "$<$<CONFIG:Debug>:-O2>")
endif()

# --- ufbx ---
add_library(ufbx_static STATIC "${ufbx_SOURCE_DIR}/ufbx.c")
target_include_directories(ufbx_static SYSTEM PUBLIC "${ufbx_SOURCE_DIR}")
if(MSVC)
  target_compile_options(ufbx_static PRIVATE /w)
else()
  target_compile_options(ufbx_static PRIVATE -w "$<$<CONFIG:Debug>:-O2>") # large files are read as fast in Debug
endif()

# --- xatlas ---
add_library(xatlas_static STATIC "${xatlas_SOURCE_DIR}/source/xatlas/xatlas.cpp")
target_include_directories(xatlas_static SYSTEM PUBLIC "${xatlas_SOURCE_DIR}/source/xatlas")
if(MSVC)
  target_compile_options(xatlas_static PRIVATE /w)
else()
  target_compile_options(xatlas_static PRIVATE -w "$<$<CONFIG:Debug>:-O2>")
endif()

# --- Engine library ---
add_library(keep STATIC ${SOURCE_FILES} ${IMGUI_SOURCE} ${MINIAUDIO_SOURCE} ${RMLUI_PLATFORM_SOURCE}
            ${IMGUIZMO_SOURCE})

# Games include the engine's headers (src/) and its third-party ones as their own
target_include_directories(keep PUBLIC
  ${ENGINE_DIR}/src
)
target_include_directories(keep SYSTEM PUBLIC ${EXTERNAL_DIR} ${miniaudio_SOURCE_DIR} ${RmlUi_SOURCE_DIR}/Backends
                           ${sol2_SOURCE_DIR}/include
                           ${ImGuizmo_SOURCE_DIR}/src ${EXTERNAL_DIR}/imgui)
target_compile_definitions(keep PRIVATE RMLUI_SDL_VERSION_MAJOR=3)
# sol2's checks on what scripts pass in; public, since every file including sol2 must agree on them
target_compile_definitions(keep PUBLIC SOL_ALL_SAFETIES_ON=1)
# Depth goes from 0 to 1, as Vulkan has it
target_compile_definitions(keep PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE)
if(NOT KEEP_DEVELOPER_TOOLS)
  target_compile_definitions(keep PRIVATE KEEP_NO_DEVELOPER_TOOLS)
endif()
target_link_libraries(keep PUBLIC
    SDL3::SDL3
    glm::glm
    nlohmann_json::nlohmann_json
    RmlUi::RmlUi
    Jolt
    lua_static
)
# Not PUBLIC: no engine header includes Recast, Detour or Vulkan, so games need neither the headers nor the flags
target_link_libraries(keep PRIVATE recast_static meshoptimizer_static xatlas_static ufbx_static
                      volk_static glslang glslang-default-resource-limits)
if(MSVC)
  target_compile_definitions(keep PUBLIC _CRT_SECURE_NO_WARNINGS)
  # sol2's templates make object files with more sections than MSVC allows by default
  target_compile_options(keep PUBLIC /bigobj)
endif()

# --- System libraries ---
if(WIN32)
    target_link_libraries(keep PUBLIC ws2_32) # the editor's MCP server (src/mcp)
elseif(NOT APPLE)
    find_package(Threads REQUIRED)
    # miniaudio needs threads and libm, and loads the audio backends (ALSA, PulseAudio...) at runtime
    target_link_libraries(keep PUBLIC Threads::Threads m ${CMAKE_DL_LIBS})
endif()

# --- Icon ---
if(WIN32)
  configure_file("${ENGINE_DIR}/cmake/icon.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/icon.rc" @ONLY)
  set(KEEP_ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/icon.rc" CACHE INTERNAL "The icon of the programs")
endif()

# --- Games ---
# keep_add_game(<target> OUTPUT_DIR <dir> SOURCES <files...> [ENGINE_ASSETS_IN_PLACE])
#
# An executable linked with the engine, built into OUTPUT_DIR (the game's bin/ folder, next to its assets/ folder).
# Next to it go SDL's shared library and bin/engine-assets: the shaders, fonts, pause menu and basic models the
# engine itself loads, which it looks for there when the game's own assets/ folder does not have them. A game folder
# is then complete: bin/, assets/ and project.json. ENGINE_ASSETS_IN_PLACE skips that copy, for the engine's own
# examples.
# KEEP_GAME_OUTPUT_DIR (a cache variable, for a game built on its own) replaces OUTPUT_DIR: the launcher's
# Export builds a Release into its own folder this way, so the game's bin/ keeps the build it was playing.
function(keep_add_game target)
  cmake_parse_arguments(GAME "ENGINE_ASSETS_IN_PLACE;FOR_PLAYERS" "OUTPUT_DIR" "SOURCES" ${ARGN})
  if(KEEP_GAME_OUTPUT_DIR)
    set(GAME_OUTPUT_DIR "${KEEP_GAME_OUTPUT_DIR}")
  elseif(NOT GAME_OUTPUT_DIR)
    set(GAME_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin")
  endif()
  if(NOT KEEP_DEVELOPER_TOOLS)
    set(GAME_FOR_PLAYERS TRUE)
  endif()
  add_executable(${target} ${GAME_SOURCES})
  target_compile_options(${target} PRIVATE ${KEEP_PATH_OPTIONS})
  if(WIN32)
    target_sources(${target} PRIVATE "${KEEP_ICON_RC}") # the icon of the .exe
  endif()
  target_link_libraries(${target} PRIVATE keep)
  # SDL's library is looked for next to the executable, where it is copied, so a game folder works wherever it goes; and
  # only there: CMake would add the folder it was built in, a path of this computer
  if(APPLE)
    set_target_properties(${target} PROPERTIES INSTALL_RPATH "@executable_path" BUILD_WITH_INSTALL_RPATH ON)
  elseif(UNIX)
    set_target_properties(${target} PROPERTIES INSTALL_RPATH "$ORIGIN" BUILD_WITH_INSTALL_RPATH ON)
  endif()
  set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${GAME_OUTPUT_DIR}")
  foreach(config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${config}" config_upper)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${config_upper} "${GAME_OUTPUT_DIR}")
  endforeach()

  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:${target}>")
  keep_copy_vulkan(${target})
  if(GAME_FOR_PLAYERS)
    if(APPLE)
      target_link_options(${target} PRIVATE -Wl,-no_exported_symbols) # strip leaves what a program exports
    endif()
    if(CMAKE_STRIP AND NOT MSVC) # no names of the source's functions; Visual Studio keeps them in a .pdb apart
      add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_STRIP} "$<TARGET_FILE:${target}>")
    endif()
  else()
    keep_copy_validation_layer(${target})
  endif()
  if(NOT GAME_ENGINE_ASSETS_IN_PLACE)
    set(engine_assets "$<TARGET_FILE_DIR:${target}>/engine-assets")
    # copyAssetFolder.cmake instead of "cmake -E copy_directory": it leaves out the .DS_Store files macOS scatters
    foreach(folder brand shaders ui/fonts ui/engine models/box models/sphere models/cylinder models/grid)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DFROM=${KEEP_ROOT}/assets/${folder}" "-DTO=${engine_assets}/${folder}"
                -P "${KEEP_ROOT}/cmake/copyAssetFolder.cmake")
    endforeach()
    # The notices of the libraries a game is built with, to ship with it
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${KEEP_ROOT}/THIRD_PARTY_LICENSES.txt" "${engine_assets}")
  endif()
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "Build completed! Executable: $<TARGET_FILE:${target}>")
endfunction()

# keep_add_project()
#
# The game of the project (docs/projects.md) whose CMakeLists.txt calls it: every .cpp in src/, built into bin/ next to
# assets/ and project.json. The program has project.json's "name", or the folder's when that cannot name a file.
function(keep_add_project)
  set(project_file "${CMAKE_CURRENT_SOURCE_DIR}/project.json")
  if(NOT EXISTS "${project_file}")
    message(FATAL_ERROR "There is no ${project_file}: docs/projects.md says what goes in it")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${project_file}") # another name is another program
  file(READ "${project_file}" project_json)
  string(JSON name ERROR_VARIABLE no_name GET "${project_json}" name)
  if(no_name OR name STREQUAL "" OR name MATCHES "^\\.\\.?$" OR name MATCHES "[/\\:*?\"<>|]")
    get_filename_component(name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
  endif()
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
  keep_add_game(game OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin" SOURCES ${sources})
  set_target_properties(game PROPERTIES OUTPUT_NAME "${name}")
endfunction()

# --- Examples ---
if(KEEP_BUILD_EXAMPLES)
  keep_add_game(engine OUTPUT_DIR "${KEEP_BIN_DIR}" SOURCES "${ENGINE_DIR}/examples/main.cpp"
                          ENGINE_ASSETS_IN_PLACE)
endif()

# --- Tools ---
# bin/runner: the prebuilt program of the projects with no C++, copied (with its engine-assets and SDL) into each Lua project's bin/
if(KEEP_BUILD_TOOLS)
  keep_add_game(runner OUTPUT_DIR "${KEEP_BIN_DIR}/runner" SOURCES "${ENGINE_DIR}/runner/main.cpp")
  # bin/runner-player: the same, for players: the launcher's Export ships it. Its developer's tools (developerTools.h)
  # are always off, whatever project.json says
  keep_add_game(runner-player FOR_PLAYERS OUTPUT_DIR "${KEEP_BIN_DIR}/runner-player"
                          SOURCES "${ENGINE_DIR}/runner/main.cpp")
  target_compile_definitions(runner-player PRIVATE KEEP_PLAYER_RUNNER)
  # bin/launcher: creates, builds and plays projects; finds the templates two folders up
  keep_add_game(launcher OUTPUT_DIR "${KEEP_BIN_DIR}/launcher" SOURCES "${ENGINE_DIR}/launcher/main.cpp")
endif()

# --- Tests ---
# bin/engine_tests: runs one C++ test (tests/cpp) or Lua test script (tests/lua) per start, deterministically; it needs a
# window and Vulkan 1.3 (on a machine with no GPU: xvfb and Mesa, see docs/development.md). tools/run_tests.py runs them all.
if(KEEP_BUILD_TESTS)
  file(GLOB TEST_SOURCES CONFIGURE_DEPENDS "${ENGINE_DIR}/tests/cpp/*.cpp")
  keep_add_game(engine_tests OUTPUT_DIR "${KEEP_BIN_DIR}" SOURCES ${TEST_SOURCES}
                          ENGINE_ASSETS_IN_PLACE)
  # bin/gpu_tests: the GPU layer (src/gpu) alone, without a window, under Vulkan's validation layer
  file(GLOB GPU_TEST_SOURCES CONFIGURE_DEPENDS "${ENGINE_DIR}/tests/gpu/*.cpp")
  keep_add_game(gpu_tests OUTPUT_DIR "${KEEP_BIN_DIR}" SOURCES ${GPU_TEST_SOURCES} ENGINE_ASSETS_IN_PLACE)
endif()

# The programs of this checkout, as the library's own sources above
if(KEEP_WARNING_OPTIONS)
  foreach(program engine runner runner-player launcher engine_tests gpu_tests)
    if(TARGET ${program})
      target_compile_options(${program} PRIVATE ${KEEP_WARNING_OPTIONS})
    endif()
  endforeach()
endif()
