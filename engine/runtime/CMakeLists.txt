moengine_add_module(
  runtime
  SOURCES
  src/asset_store.cc
  src/audio_system.cc
  src/device_functions.cc
  src/engine.cc
  src/fixed_clock.cc
  src/game.cc
  src/game_package.cc
  src/physics_functions.cc
  src/physics_system.cc
  src/player.cc
  src/program_functions.cc
  src/project_settings.cc
  src/render_system.cc
  src/save_data.cc
  src/ui_system.cc
  TESTS
  tests/asset_store_test.cc
  tests/engine_test.cc
  tests/fixed_clock_test.cc
  tests/game_package_test.cc
  tests/game_test.cc
  tests/player_test.cc
  tests/project_settings_test.cc
  tests/save_data_test.cc
  tests/script_reference_test.cc
  tests/systems_test.cc
  tests/ui_system_test.cc
  DEPENDS
  moengine::assets
  moengine::audio
  moengine::core
  moengine::physics
  moengine::platform
  moengine::reflect
  moengine::renderer
  moengine::scene
  moengine::script
  moengine::ui)

if(MOENGINE_BUILD_TESTS)
  target_link_libraries(moengine_runtime_tests
                        PRIVATE moengine_renderer_test_support)
  # For temp_dir.h and cube_file.h.
  target_include_directories(
    moengine_runtime_tests PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests"
                                   "${PROJECT_SOURCE_DIR}/engine/physics/tests")
  target_compile_definitions(
    moengine_runtime_tests
    PRIVATE MOENGINE_REFERENCE_DIRECTORY="${PROJECT_SOURCE_DIR}/docs/reference")
endif()
