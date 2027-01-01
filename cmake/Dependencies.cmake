# Fetches third-party code at the versions pinned in dependencies.json.
#
# For offline work, set FETCHCONTENT_SOURCE_DIR_<NAME> to a local copy.
include(FetchContent)

set(MOENGINE_DEPENDENCIES_FILE "${CMAKE_CURRENT_LIST_DIR}/dependencies.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                                       "${MOENGINE_DEPENDENCIES_FILE}")

if(APPLE)
  set(MOENGINE_PLATFORM "macos-aarch64")
elseif(WIN32)
  set(MOENGINE_PLATFORM "windows-x86_64")
else()
  set(MOENGINE_PLATFORM "linux-x86_64")
endif()

# Declares a source dependency, or a prebuilt one that has an archive for the
# current platform. Further arguments are passed to FetchContent_Declare.
function(moengine_declare_dependency name)
  file(READ "${MOENGINE_DEPENDENCIES_FILE}" manifest)
  string(JSON archives ERROR_VARIABLE no_archives GET "${manifest}" "${name}"
         archives)
  if(no_archives)
    string(JSON repository GET "${manifest}" "${name}" repository)
    string(JSON commit GET "${manifest}" "${name}" commit)
    string(JSON sha256 GET "${manifest}" "${name}" sha256)
    set(url "https://github.com/${repository}/archive/${commit}.tar.gz")
  else()
    string(JSON url GET "${archives}" "${MOENGINE_PLATFORM}" url)
    string(JSON sha256 GET "${archives}" "${MOENGINE_PLATFORM}" sha256)
  endif()
  FetchContent_Declare(
    ${name}
    URL "${url}"
    URL_HASH "SHA256=${sha256}"
    DOWNLOAD_EXTRACT_TIMESTAMP OFF
    EXCLUDE_FROM_ALL SYSTEM ${ARGN})
endfunction()

moengine_declare_dependency(glm)
moengine_declare_dependency(nlohmann_json)
set(JSON_BuildTests OFF CACHE INTERNAL "")
moengine_declare_dependency(entt)

moengine_declare_dependency(glfw)
set(GLFW_BUILD_DOCS OFF CACHE INTERNAL "")
set(GLFW_BUILD_EXAMPLES OFF CACHE INTERNAL "")
set(GLFW_BUILD_TESTS OFF CACHE INTERNAL "")
set(GLFW_INSTALL OFF CACHE INTERNAL "")

# NVRHI uses the Vulkan-Headers target if it already exists.
moengine_declare_dependency(vulkan_headers)
moengine_declare_dependency(nvrhi)
set(NVRHI_INSTALL OFF CACHE INTERNAL "")
set(NVRHI_WITH_DX12 OFF CACHE INTERNAL "")

moengine_declare_dependency(slang)

# These have no CMake project in their root directory.
moengine_declare_dependency(mikktspace)
moengine_declare_dependency(stb)
moengine_declare_dependency(xxhash)

FetchContent_MakeAvailable(glm nlohmann_json entt glfw vulkan_headers nvrhi slang
                           mikktspace stb xxhash)
foreach(name IN ITEMS stb xxhash)
  add_library(${name} INTERFACE)
  target_include_directories(${name} SYSTEM INTERFACE "${${name}_SOURCE_DIR}")
endforeach()
# Only the parts that draw TrueType and OpenType fonts, not the whole project.
moengine_declare_dependency(freetype SOURCE_SUBDIR none)
FetchContent_MakeAvailable(freetype)
add_library(freetype STATIC EXCLUDE_FROM_ALL)
foreach(source IN ITEMS base/ftbase base/ftinit base/ftsystem base/ftdebug
                        cff/cff psaux/psaux pshinter/pshinter psnames/psnames
                        sfnt/sfnt smooth/smooth truetype/truetype)
  target_sources(freetype PRIVATE "${freetype_SOURCE_DIR}/src/${source}.c")
endforeach()
target_include_directories(
  freetype SYSTEM PUBLIC "${freetype_SOURCE_DIR}/include"
                         "${CMAKE_CURRENT_LIST_DIR}/freetype")
target_compile_definitions(
  freetype
  PUBLIC FT_CONFIG_OPTIONS_H=<freetype_options.h>
         FT_CONFIG_MODULES_H=<freetype_modules.h>
  PRIVATE FT2_BUILD_LIBRARY)
# MikkTSpace rotates bits with a shift by 32, which is undefined, whenever its
# random number ends in five zeros. Compile a copy where the shift is by 0, which
# is what processors do anyway, so that tangents stay the same as elsewhere.
file(READ "${mikktspace_SOURCE_DIR}/mikktspace.c" source)
string(REPLACE "(uSeed>>(32-t))" "(uSeed>>((32-t)&31))" fixed "${source}")
if(fixed STREQUAL source)
  message(FATAL_ERROR "MikkTSpace has changed. Is this fix still needed?")
endif()
file(
  CONFIGURE
  OUTPUT "${PROJECT_BINARY_DIR}/mikktspace_fixed.c"
  CONTENT "/* Changed by moengine: see cmake/Dependencies.cmake. */\n@fixed@"
  @ONLY)
add_library(mikktspace STATIC EXCLUDE_FROM_ALL
            "${PROJECT_BINARY_DIR}/mikktspace_fixed.c")
target_include_directories(mikktspace SYSTEM
                           PUBLIC "${mikktspace_SOURCE_DIR}")

# fastgltf uses these two if they exist, and would otherwise download them.
moengine_declare_dependency(simdutf)
set(SIMDUTF_TESTS OFF CACHE INTERNAL "")
set(SIMDUTF_TOOLS OFF CACHE INTERNAL "")
set(SIMDUTF_ICONV OFF CACHE INTERNAL "")
# Only the amalgamated source is needed, not the project.
moengine_declare_dependency(simdjson SOURCE_SUBDIR none)
FetchContent_MakeAvailable(simdutf simdjson)
add_library(simdjson STATIC EXCLUDE_FROM_ALL
            "${simdjson_SOURCE_DIR}/singleheader/simdjson.cpp")
add_library(simdjson::simdjson ALIAS simdjson)
target_include_directories(simdjson SYSTEM
                           PUBLIC "${simdjson_SOURCE_DIR}/singleheader")
moengine_declare_dependency(fastgltf)
set(FASTGLTF_DOWNLOAD_SIMDJSON OFF CACHE INTERNAL "")
set(FASTGLTF_DOWNLOAD_SIMDUTF OFF CACHE INTERNAL "")
set(FASTGLTF_ENABLE_INSTALL OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(fastgltf)

# Its project is in a subdirectory. Games must also run on older processors, so
# only instructions that every x86-64 processor since 2009 has are used.
moengine_declare_dependency(jolt SOURCE_SUBDIR Build)
foreach(
  option IN
  ITEMS USE_AVX
        USE_AVX2
        USE_LZCNT
        USE_TZCNT
        USE_F16C
        USE_FMADD
        OVERRIDE_CXX_FLAGS
        GENERATE_DEBUG_SYMBOLS
        INTERPROCEDURAL_OPTIMIZATION
        FLOATING_POINT_EXCEPTIONS_ENABLED
        ENABLE_ALL_WARNINGS
        DEBUG_RENDERER_IN_DEBUG_AND_RELEASE
        PROFILER_IN_DEBUG_AND_RELEASE
        ENABLE_OBJECT_STREAM
        ENABLE_INSTALL
        JPH_USE_DX12
        JPH_USE_VK
        JPH_USE_MTL
        JPH_USE_CPU_COMPUTE)
  set(${option} OFF CACHE INTERNAL "")
endforeach()
# We derive from its classes, and our code is compiled with type information.
set(CPP_RTTI_ENABLED ON CACHE INTERNAL "")
set(USE_STATIC_MSVC_RUNTIME_LIBRARY ON CACHE INTERNAL "")  # As everything else.
set(OBJECT_LAYER_BITS 32 CACHE INTERNAL "")
FetchContent_MakeAvailable(jolt)
if(MOENGINE_SANITIZERS MATCHES "thread")
  # Jolt misses that GCC checks threads if <memory> was included before it. The
  # value has to be empty, to match its own definition.
  target_compile_definitions(Jolt PUBLIC JPH_TSAN_ENABLED=)
endif()

# NVRHI does not declare that its Vulkan part uses the common part. Linkers that
# depend on the order of libraries need to know.
target_link_libraries(nvrhi_vk INTERFACE nvrhi)
# It keeps what commands use until the GPU has done them, except for images that
# are cleared or resolved. Replacing such an image, as when a window changes its
# size, could then end in a lost device. Compile a copy that keeps them too.
file(READ "${nvrhi_SOURCE_DIR}/src/vulkan/vulkan-texture.cpp" source)
string(
  REPLACE
    "        assert(m_CurrentCmdBuf);
        
        subresources = subresources.resolve(texture->desc, false);
"
    "        assert(m_CurrentCmdBuf);
        m_CurrentCmdBuf->referencedResources.push_back(texture);

        subresources = subresources.resolve(texture->desc, false);
"
    cleared
    "${source}")
string(
  REPLACE
    "        std::vector<vk::ImageResolve> regions;
"
    "        m_CurrentCmdBuf->referencedResources.push_back(dest);
        m_CurrentCmdBuf->referencedResources.push_back(src);
        std::vector<vk::ImageResolve> regions;
"
    fixed
    "${cleared}")
string(REGEX MATCHALL "referencedResources.push_back\\(texture\\)" matches "${fixed}")
list(LENGTH matches count)
if(NOT count EQUAL 2 OR cleared STREQUAL fixed)
  message(FATAL_ERROR "NVRHI has changed. Is this fix still needed?")
endif()
file(
  CONFIGURE
  OUTPUT "${PROJECT_BINARY_DIR}/vulkan-texture_fixed.cpp"
  CONTENT "// Changed by moengine: see cmake/Dependencies.cmake.\n@fixed@"
  @ONLY)
get_target_property(sources nvrhi_vk SOURCES)
list(FILTER sources EXCLUDE REGEX "vulkan-texture\\.cpp$")
set_target_properties(nvrhi_vk PROPERTIES SOURCES "${sources}")
target_sources(nvrhi_vk PRIVATE "${PROJECT_BINARY_DIR}/vulkan-texture_fixed.cpp")
target_include_directories(nvrhi_vk PRIVATE "${nvrhi_SOURCE_DIR}/src/vulkan")

find_program(
  MOENGINE_SLANGC slangc
  PATHS "${slang_SOURCE_DIR}/bin"
  NO_DEFAULT_PATH NO_CACHE REQUIRED)

if(APPLE)
  moengine_declare_dependency(moltenvk)
  FetchContent_MakeAvailable(moltenvk)
  set(MOENGINE_MOLTENVK_LIBRARY
      "${moltenvk_SOURCE_DIR}/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib")
endif()

if(MOENGINE_BUILD_TESTS)
  moengine_declare_dependency(googletest)
  set(INSTALL_GTEST OFF CACHE INTERNAL "")
  # It would otherwise choose a runtime library by itself.
  set(gtest_force_shared_crt ON CACHE INTERNAL "")
  FetchContent_MakeAvailable(googletest)
endif()

# The font of the game's UI.
moengine_declare_dependency(roboto)
FetchContent_MakeAvailable(roboto)

# Only the single source file is needed, not the project. It decodes Ogg Vorbis if
# it finds stb_vorbis.
moengine_declare_dependency(miniaudio SOURCE_SUBDIR none)
FetchContent_MakeAvailable(miniaudio)
# stb_vorbis fills a table for checksums whenever a file is opened, which is a race
# between threads. Compile a copy without the table. Checksums are only needed for
# seeking, so it does not matter that this takes a little longer.
file(READ "${stb_SOURCE_DIR}/stb_vorbis.c" source)
string(REPLACE "   crc32_init(); // always" "   // always" fixed "${source}")
string(
  REPLACE
    "   return (crc << 8) ^ crc_table[byte ^ (crc >> 24)];"
    "   int i;
   crc ^= (uint32) byte << 24;
   for (i=0; i < 8; ++i)
      crc = (crc << 1) ^ (crc >= (1U<<31) ? CRC32_POLY : 0);
   return crc;"
    fixed
    "${fixed}")
string(
  REGEX
  REPLACE "static uint32 crc_table.*static __forceinline uint32 crc32_update"
          "static __forceinline uint32 crc32_update" fixed "${fixed}")
if(fixed MATCHES "crc_table|crc32_init" OR NOT fixed MATCHES "crc \\^= ")
  message(FATAL_ERROR "stb_vorbis has changed. Is this fix still needed?")
endif()
file(
  CONFIGURE
  OUTPUT "${PROJECT_BINARY_DIR}/audio_fixed/stb_vorbis_fixed.c"
  CONTENT "/* Changed by moengine: see cmake/Dependencies.cmake. */\n@fixed@"
  @ONLY)
# Its FLAC decoder looks up what the processor can do whenever a file is opened,
# with the same problem. Compile a copy that does it once, behind a lock, and that
# does not hide this code from the thread sanitizer.
file(READ "${miniaudio_SOURCE_DIR}/miniaudio.h" source)
string(
  REPLACE
    "    ma_dr_flac__init_cpu_caps();"
    "    {
        static ma_spinlock lock = 0;
        static ma_bool32 isDone = MA_FALSE;
        ma_spinlock_lock(&lock);
        if (!isDone) {
            ma_dr_flac__init_cpu_caps();
            isDone = MA_TRUE;
        }
        ma_spinlock_unlock(&lock);
    }"
    fixed
    "${source}")
string(REPLACE "MA_DR_FLAC_NO_THREAD_SANITIZE __attribute__((no_sanitize(\"thread\")))"
               "MA_DR_FLAC_NO_THREAD_SANITIZE" checked "${fixed}")
if(fixed STREQUAL source OR checked STREQUAL fixed)
  message(FATAL_ERROR "miniaudio has changed. Is this fix still needed?")
endif()
file(
  CONFIGURE
  OUTPUT "${PROJECT_BINARY_DIR}/audio_fixed/miniaudio_fixed.h"
  CONTENT "/* Changed by moengine: see cmake/Dependencies.cmake. */\n@checked@"
  @ONLY)
add_library(miniaudio STATIC EXCLUDE_FROM_ALL
            "${CMAKE_CURRENT_LIST_DIR}/miniaudio.c")
target_include_directories(miniaudio SYSTEM PUBLIC "${miniaudio_SOURCE_DIR}")
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION
                                            MA_NO_RESOURCE_MANAGER)
target_include_directories(miniaudio
                           PRIVATE "${PROJECT_BINARY_DIR}/audio_fixed")
# Damaged files make the decoders exceed the range of signed numbers in many
# places. This makes that wrap around instead of being undefined. MSVC always does.
if(NOT MSVC)
  target_compile_options(miniaudio PRIVATE -fwrapv)
endif()
if(UNIX)
  find_package(Threads REQUIRED)
  target_link_libraries(miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# Has no CMake project. Without the libraries that reach out of the sandbox.
moengine_declare_dependency(lua)
FetchContent_MakeAvailable(lua)
set(lua_sources
    lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump lfunc lgc
    llex lmathlib lmem lobject lopcodes lparser lstate lstring lstrlib ltable
    ltablib ltm lundump lutf8lib lvm lzio)
list(TRANSFORM lua_sources PREPEND "${lua_SOURCE_DIR}/")
list(TRANSFORM lua_sources APPEND ".c")
# The search for a pattern can take years, and Lua calls no hook during it, so the
# limits of scripts would not stop it. Compile a copy that calls the hook after
# every 1000 steps, as Lua does after 1000 instructions of a script.
file(READ "${lua_SOURCE_DIR}/lstrlib.c" source)
string(REPLACE "  int matchdepth;  /* control" "  int steps;
  int matchdepth;  /* control" declared "${source}")
string(REPLACE "  ms->src_init = s;
" "  ms->steps = 0;
  ms->src_init = s;
" prepared "${declared}")
string(
  REPLACE
    "  if (l_unlikely(ms->matchdepth-- == 0))
"
    "  if (l_unlikely(++ms->steps == 1000)) {
    lua_Hook hook = lua_gethook(ms->L);
    ms->steps = 0;
    if (hook) {
      luaL_checkstack(ms->L, LUA_MINSTACK, \"too many captures\");
      hook(ms->L, NULL);
    }
  }
  if (l_unlikely(ms->matchdepth-- == 0))
"
    fixed
    "${prepared}")
if(declared STREQUAL source OR prepared STREQUAL declared OR fixed STREQUAL
                                                          prepared)
  message(FATAL_ERROR "Lua has changed. Is this fix still needed?")
endif()
file(
  CONFIGURE
  OUTPUT "${PROJECT_BINARY_DIR}/lstrlib_fixed.c"
  CONTENT "/* Changed by moengine: see cmake/Dependencies.cmake. */\n@fixed@"
  @ONLY)
list(REMOVE_ITEM lua_sources "${lua_SOURCE_DIR}/lstrlib.c")
list(APPEND lua_sources "${PROJECT_BINARY_DIR}/lstrlib_fixed.c")
add_library(lua STATIC EXCLUDE_FROM_ALL ${lua_sources})
target_include_directories(lua SYSTEM PUBLIC "${lua_SOURCE_DIR}")
set(lua_config "${CMAKE_CURRENT_LIST_DIR}/lua_config.h")
if(MSVC)
  target_compile_options(lua PRIVATE "/FI${lua_config}")
else()
  target_compile_options(lua PRIVATE -include "${lua_config}")
endif()
set_source_files_properties(
  ${lua_sources} PROPERTIES OBJECT_DEPENDS "${lua_config}")
if(UNIX)
  # Faster error handling.
  target_compile_definitions(lua PRIVATE LUA_USE_POSIX)
endif()

# Compresses packages. Its own project can do much that we do not need, and uses
# assembler on some platforms only.
moengine_declare_dependency(zstd SOURCE_SUBDIR none)
FetchContent_MakeAvailable(zstd)
file(GLOB zstd_sources "${zstd_SOURCE_DIR}/lib/common/*.c"
     "${zstd_SOURCE_DIR}/lib/compress/*.c"
     "${zstd_SOURCE_DIR}/lib/decompress/*.c")
add_library(zstd STATIC EXCLUDE_FROM_ALL ${zstd_sources})
target_include_directories(zstd SYSTEM PUBLIC "${zstd_SOURCE_DIR}/lib")
target_compile_definitions(zstd PRIVATE ZSTD_DISABLE_ASM)

# The window of the editor. Exported games never contain it. Only a few files are
# needed, and none of the backends, because the editor draws a Canvas.
moengine_declare_dependency(imgui)
moengine_declare_dependency(imguizmo SOURCE_SUBDIR none)
FetchContent_MakeAvailable(imgui imguizmo)
add_library(
  imgui STATIC EXCLUDE_FROM_ALL
  "${imgui_SOURCE_DIR}/imgui.cpp" "${imgui_SOURCE_DIR}/imgui_draw.cpp"
  "${imgui_SOURCE_DIR}/imgui_tables.cpp" "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
  "${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp"
  "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp")
target_include_directories(imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}"
                                               "${imguizmo_SOURCE_DIR}/src")
target_compile_definitions(
  imgui
  # Whoever links it has to define the hooks that tell where widgets are.
  PUBLIC IMGUI_ENABLE_TEST_ENGINE IMGUI_DISABLE_OBSOLETE_FUNCTIONS
         IMGUI_DISABLE_DEMO_WINDOWS
         IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
target_compile_features(imgui PRIVATE cxx_std_20)
