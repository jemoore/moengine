moengine_add_module(
  renderer
  SOURCES
  src/graphics_device.cc
  DEPENDS
  moengine::core
  moengine::platform
  PRIVATE_DEPENDS
  nvrhi
  nvrhi_vk
  Vulkan::Headers)

# NVRHI's sources define this too. Our use of vulkan.hpp has to match.
target_compile_definitions(moengine_renderer
                           PRIVATE VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)

if(MOENGINE_BUILD_TESTS)
  add_executable(moengine_graphics_probe tests/graphics_probe_test.cc
                                         tests/process_memory.cc
                                         tests/sanitizer_suppressions.cc)
  target_link_libraries(
    moengine_graphics_probe PRIVATE moengine_renderer moengine_options nvrhi
                                    GTest::gtest_main ${CMAKE_DL_LIBS})
  target_include_directories(moengine_graphics_probe PRIVATE src)
  moengine_target_shaders(
    moengine_graphics_probe
    SOURCE
    tests/shaders/probe.slang
    ENTRIES
    vertex:FullscreenVs
    vertex:RectangleVs
    vertex:StripesVs
    vertex:MeshVs
    vertex:MeshDepthVs
    fragment:ConstantPs
    fragment:PatternPs
    fragment:CascadePs
    fragment:DepthSamplePs
    fragment:StripesPs
    fragment:MeshPs
    compute:PatternCs
    compute:CubeWriteCs
    compute:CubeReadCs)
  if(APPLE)
    target_compile_definitions(
      moengine_graphics_probe
      PRIVATE MOENGINE_VULKAN_LIBRARY="${MOENGINE_MOLTENVK_LIBRARY}")
  endif()
  # The other suites need a display, a long time or a real GPU.
  gtest_discover_tests(
    moengine_graphics_probe
    TEST_PREFIX "renderer."
    TEST_FILTER "GraphicsProbe.*"
    PROPERTIES TIMEOUT 120)
endif()
