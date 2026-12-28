moengine_add_module(
  editor
  SOURCES
  src/asset_meta.cc
  src/asset_pipeline.cc
  src/importer.cc
  TESTS
  tests/asset_meta_test.cc
  tests/asset_pipeline_test.cc
  tests/importer_test.cc
  DEPENDS
  moengine::assets
  moengine::core
  moengine::reflect)

if(MOENGINE_BUILD_TESTS)
  # For temp_dir.h.
  target_include_directories(moengine_editor_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
endif()
