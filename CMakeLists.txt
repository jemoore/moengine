cmake_minimum_required(VERSION 3.25)

# Apple Silicon only. Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "")

project(
  moengine
  VERSION 0.1.0
  DESCRIPTION "3D game engine"
  LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "Use a separate build directory, e.g. a CMake preset.")
endif()

option(MOENGINE_BUILD_TESTS "Build tests" ${PROJECT_IS_TOP_LEVEL})

# Set globally: dependencies must use the same standard as the engine.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# A part of each program, so that players of exported games need not install it.
# The policy makes dependencies for old versions of CMake use it, too.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CompilerOptions)
include(Dependencies)
include(Module)
include(EmbedFile)
include(Shaders)

if(MOENGINE_BUILD_TESTS)
  enable_testing()
  include(GoogleTest)
endif()

add_subdirectory(engine)
add_subdirectory(apps/player)

# Everything that must not be part of an exported game.
add_subdirectory(editor)
add_subdirectory(editor_ui)
add_subdirectory(apps/editor)
