moengine_add_module(
  editor
  SOURCES
  src/asset_meta.cc
  src/asset_pipeline.cc
  src/asset_watcher.cc
  src/environment_builder.cc
  src/environment_importer.cc
  src/gltf_importer.cc
  src/hdr_image.cc
  src/image.cc
  src/importer.cc
  src/mesh_builder.cc
  src/texture_builder.cc
  src/texture_importer.cc
  TESTS
  tests/asset_meta_test.cc
  tests/asset_pipeline_test.cc
  tests/asset_watcher_test.cc
  tests/environment_test.cc
  tests/gltf_importer_test.cc
  tests/gltf_samples_picture_test.cc
  tests/gltf_samples_test.cc
  tests/hdr_image_test.cc
  tests/image_files.cc
  tests/image_test.cc
  tests/importer_test.cc
  tests/mesh_builder_test.cc
  tests/texture_builder_test.cc
  tests/texture_importer_test.cc
  DEPENDS
  moengine::assets
  moengine::core
  moengine::reflect
  moengine::renderer
  moengine::scene
  PRIVATE_DEPENDS
  fastgltf::fastgltf
  mikktspace
  stb)

if(MOENGINE_BUILD_TESTS)
  target_link_libraries(moengine_editor_tests
                        PRIVATE stb moengine_renderer_test_support)
  # For temp_dir.h.
  target_include_directories(moengine_editor_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
  target_compile_definitions(
    moengine_editor_tests
    PRIVATE
      MOENGINE_GLTF_SAMPLES_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/tests/gltf_samples"
  )
endif()

# Without optimization, importing one HDRI would take minutes.
if(NOT MSVC)
  set_source_files_properties(src/environment_builder.cc
                              PROPERTIES COMPILE_OPTIONS -O2)
endif()
