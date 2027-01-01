moengine_add_module(
  scene
  SOURCES
  src/component_registry.cc
  src/entity_snapshot.cc
  src/prefab.cc
  src/scene.cc
  src/scene_file.cc
  TESTS
  tests/entity_snapshot_test.cc
  tests/prefab_test.cc
  tests/scene_file_fuzz_test.cc
  tests/scene_file_test.cc
  tests/scene_test.cc
  DEPENDS
  moengine::core
  moengine::reflect
  EnTT::EnTT)

# Store components without fields like all others, so that generic code need not
# treat them differently. Every user of EnTT must see the same setting.
target_compile_definitions(moengine_scene PUBLIC ENTT_NO_ETO)

if(MOENGINE_BUILD_TESTS)
  target_include_directories(moengine_scene_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
endif()
