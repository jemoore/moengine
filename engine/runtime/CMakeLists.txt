moengine_add_module(
  runtime
  SOURCES
  src/audio_system.cc
  src/engine.cc
  src/fixed_clock.cc
  src/physics_system.cc
  src/render_system.cc
  src/ui_system.cc
  TESTS
  tests/engine_test.cc
  tests/fixed_clock_test.cc
  tests/systems_test.cc
  tests/ui_system_test.cc
  DEPENDS
  moengine::audio
  moengine::core
  moengine::physics
  moengine::platform
  moengine::renderer
  moengine::scene
  moengine::script
  moengine::ui)

if(MOENGINE_BUILD_TESTS)
  target_link_libraries(moengine_runtime_tests
                        PRIVATE moengine_renderer_test_support)
endif()
