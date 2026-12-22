cmake_minimum_required(VERSION 3.14)
project(MyGame C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build." FORCE)
endif()

# The engine: a Keep checkout (KEEP_DIR), or else downloaded from GitHub.
# Its dependencies (SDL, RmlUi...) download on the first configure; set the CPM_SOURCE_CACHE environment variable to a
# folder to share those downloads between projects.
set(KEEP_DIR "@ENGINE_DIR@" CACHE PATH "Path to a Keep checkout (empty: download it)")
if(KEEP_DIR AND EXISTS "${KEEP_DIR}/CMakeLists.txt")
  add_subdirectory("${KEEP_DIR}" keep)
else()
  include(FetchContent)
  FetchContent_Declare(keep GIT_REPOSITORY https://github.com/phmuni/keep.git GIT_TAG main)
  FetchContent_MakeAvailable(keep)
endif()

# The game: src/*.cpp, built into bin/ next to assets/. bin/ and assets/ together are the game to ship.
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
keep_add_game(MyGame OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin" SOURCES ${GAME_SOURCES})
