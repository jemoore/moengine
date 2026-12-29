# moengine_options: flags for our own code only, never for dependencies.
add_library(moengine_options INTERFACE)

if(MSVC)
  target_compile_options(moengine_options INTERFACE /W4 /WX /permissive- /utf-8
                                                    /Zc:__cplusplus)
  # The last one stops warnings that steer standard C++ to Microsoft's own
  # functions.
  target_compile_definitions(
    moengine_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
                               _CRT_SECURE_NO_WARNINGS)
  # As on Linux and macOS. The default of 1 MB is too little for debug builds
  # when scripts nest calls as deeply as Lua allows.
  target_link_options(moengine_options INTERFACE /STACK:8388608)
else()
  target_compile_options(
    moengine_options
    INTERFACE -Wall
              -Wextra
              -Wpedantic
              -Wshadow
              -Wconversion
              -Wnon-virtual-dtor
              -Wold-style-cast
              # Designated initializers leave fields at zero on purpose.
              -Wno-missing-field-initializers
              -Werror)
endif()

# Instrumentation applies to everything, dependencies included, so that all
# code in a binary agrees on it.
set(MOENGINE_SANITIZERS "" CACHE STRING
    "Sanitizers to enable, e.g. 'address,undefined' or 'thread'")
if(MOENGINE_SANITIZERS)
  if(MSVC)
    message(FATAL_ERROR "MOENGINE_SANITIZERS supports Clang and GCC only.")
  endif()
  add_compile_options(-fsanitize=${MOENGINE_SANITIZERS}
                      -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${MOENGINE_SANITIZERS})
endif()

option(MOENGINE_COVERAGE "Instrument for coverage (gcov format)" OFF)
if(MOENGINE_COVERAGE)
  if(MSVC)
    message(FATAL_ERROR "MOENGINE_COVERAGE supports Clang and GCC only.")
  endif()
  # Threads that count at the same time would otherwise lose counts, and gcov then
  # reports impossible numbers.
  add_compile_options(--coverage -fprofile-update=atomic)
  add_link_options(--coverage)
endif()
