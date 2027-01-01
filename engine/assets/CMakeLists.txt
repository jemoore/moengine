moengine_add_module(
  assets
  SOURCES
  src/binary.cc
  src/content_hash.cc
  src/cooked_file.cc
  src/environment_map.cc
  src/material.cc
  src/mesh.cc
  src/original_file.cc
  src/package.cc
  src/texture.cc
  TESTS
  tests/asset_cache_test.cc
  tests/binary_test.cc
  tests/content_hash_test.cc
  tests/cooked_file_test.cc
  tests/decoder_fuzz_test.cc
  tests/environment_map_test.cc
  tests/material_test.cc
  tests/mesh_test.cc
  tests/package_test.cc
  tests/texture_test.cc
  DEPENDS
  moengine::core
  moengine::reflect
  PRIVATE_DEPENDS
  xxhash
  zstd)

if(MOENGINE_BUILD_TESTS)
  # For temp_dir.h.
  target_include_directories(moengine_assets_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
endif()
