moengine_add_module(
  renderer
  SOURCES
  src/brdf_table.cc
  src/canvas_pass.cc
  src/components.cc
  src/draw_list.cc
  src/gpu_assets.cc
  src/gpu_timers.cc
  src/graphics_device.cc
  src/light_clusters.cc
  src/line_pass.cc
  src/local_shadows.cc
  src/occlusion_pass.cc
  src/overlay_pass.cc
  src/render_scene.cc
  src/renderer.cc
  src/scene_data.cc
  src/scene_renderer.cc
  src/shadow_cascades.cc
  src/shadow_pass.cc
  DEPENDS
  moengine::assets
  moengine::core
  moengine::platform
  moengine::reflect
  moengine::scene
  PRIVATE_DEPENDS
  nvrhi
  nvrhi_vk
  Vulkan::Headers)

# NVRHI's sources define this too. Our use of vulkan.hpp has to match.
target_compile_definitions(moengine_renderer
                           PRIVATE VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)

moengine_target_shaders(
  moengine_renderer SOURCE "${PROJECT_SOURCE_DIR}/shaders/brdf_table.slang"
  ENTRIES compute:BrdfTableCs)
moengine_target_shaders(
  moengine_renderer SOURCE "${PROJECT_SOURCE_DIR}/shaders/canvas.slang" ENTRIES
  vertex:CanvasVs fragment:CanvasPs)
moengine_target_shaders(
  moengine_renderer SOURCE "${PROJECT_SOURCE_DIR}/shaders/lines.slang" ENTRIES
  vertex:LineVs fragment:LinePs fragment:LineMultisampledPs)
moengine_target_shaders(
  moengine_renderer
  SOURCE
  "${PROJECT_SOURCE_DIR}/shaders/occlusion.slang"
  ENTRIES
  compute:OcclusionCopyCs
  compute:OcclusionCopyMultisampledCs
  compute:OcclusionCs
  compute:OcclusionBlurCs)

moengine_target_shaders(
  moengine_renderer SOURCE "${PROJECT_SOURCE_DIR}/shaders/overlay.slang" ENTRIES
  vertex:OverlayVs fragment:OverlayPs)
moengine_target_shaders(
  moengine_renderer
  SOURCE
  "${PROJECT_SOURCE_DIR}/shaders/scene.slang"
  ENTRIES
  vertex:SceneVs
  fragment:NormalPs
  fragment:NormalMaskedPs
  fragment:ScenePs
  vertex:ObjectIdVs
  fragment:ObjectIdPs
  vertex:SkyVs
  fragment:SkyPs)
moengine_target_shaders(
  moengine_renderer
  SOURCE
  "${PROJECT_SOURCE_DIR}/shaders/shadow_map.slang"
  ENTRIES
  vertex:ShadowVs
  vertex:ShadowMaskedVs
  fragment:ShadowMaskedPs)
moengine_target_shaders(
  moengine_renderer SOURCE "${PROJECT_SOURCE_DIR}/shaders/tonemap.slang" ENTRIES
  vertex:TonemapVs fragment:TonemapPs)

if(MOENGINE_BUILD_TESTS)
  # What GPU tests share.
  add_library(moengine_renderer_test_support STATIC
              tests/cube_scene.cc tests/image.cc tests/test_gpu.cc)
  # Compiled into each executable. Nothing refers to it by name, so the linker
  # would leave it out of a library.
  target_sources(
    moengine_renderer_test_support
    INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/tests/sanitizer_suppressions.cc")
  target_include_directories(moengine_renderer_test_support PUBLIC src tests)
  target_link_libraries(
    moengine_renderer_test_support
    PUBLIC moengine_renderer nvrhi GTest::gtest
    PRIVATE moengine_options stb ${CMAKE_DL_LIBS})
  target_compile_definitions(
    moengine_renderer_test_support
    PUBLIC
      MOENGINE_GOLDEN_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
      MOENGINE_GOLDEN_FAILURE_DIRECTORY="${PROJECT_BINARY_DIR}/golden_failures"
      $<$<PLATFORM_ID:Darwin>:MOENGINE_VULKAN_LIBRARY="${MOENGINE_MOLTENVK_LIBRARY}">
  )
  moengine_target_shaders(
    moengine_renderer_test_support
    SOURCE
    tests/shaders/cube.slang
    ENTRIES
    compute:TextureCs
    vertex:CubeVs
    fragment:CubePs)

  add_executable(
    moengine_renderer_tests
    tests/brdf_test.cc tests/components_test.cc tests/cube_test.cc tests/draw_list_test.cc
    tests/gpu_assets_test.cc tests/graphics_device_test.cc
    tests/image_test.cc tests/light_clusters_test.cc tests/local_shadows_test.cc tests/render_scene_test.cc tests/renderer_test.cc
    tests/shadow_cascades_test.cc)
  target_link_libraries(
    moengine_renderer_tests PRIVATE moengine_renderer_test_support
                                    moengine_options GTest::gmock_main)
  moengine_target_shaders(
    moengine_renderer_tests SOURCE tests/shaders/brdf_test.slang ENTRIES
    compute:SpecularCs)
  gtest_discover_tests(
    moengine_renderer_tests
    TEST_PREFIX "renderer."
    DISCOVERY_TIMEOUT ${MOENGINE_DISCOVERY_TIMEOUT}
    PROPERTIES TIMEOUT 120)

  # Measures the budgets in docs/design/02-renderer.md.
  add_executable(moengine_render_benchmark tests/render_benchmark.cc)
  target_link_libraries(
    moengine_render_benchmark PRIVATE moengine_renderer_test_support
                                      moengine_options)

  add_executable(moengine_cube tests/cube_main.cc)
  target_link_libraries(moengine_cube PRIVATE moengine_renderer_test_support
                                              moengine_options)

  add_executable(moengine_graphics_probe tests/graphics_probe_test.cc
                                         tests/process_memory.cc)
  target_link_libraries(
    moengine_graphics_probe PRIVATE moengine_renderer_test_support
                                    moengine_options GTest::gtest_main)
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
  # The other suites need a display, a long time or a real GPU.
  gtest_discover_tests(
    moengine_graphics_probe
    TEST_PREFIX "renderer."
    TEST_FILTER "GraphicsProbe.*"
    DISCOVERY_TIMEOUT ${MOENGINE_DISCOVERY_TIMEOUT}
    PROPERTIES TIMEOUT 120)
endif()
