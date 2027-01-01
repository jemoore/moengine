moengine_add_module(
  audio
  SOURCES
  src/audio_clip.cc
  src/audio_device.cc
  src/audio_mixer.cc
  src/audio_world.cc
  src/components.cc
  TESTS
  tests/audio_clip_test.cc
  tests/audio_mixer_test.cc
  tests/audio_world_test.cc
  DEPENDS
  moengine::assets
  moengine::core
  moengine::reflect
  moengine::scene
  PRIVATE_DEPENDS
  miniaudio)

if(MOENGINE_BUILD_TESTS)
  target_include_directories(moengine_audio_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
  target_compile_definitions(
    moengine_audio_tests
    PRIVATE MOENGINE_CLIPS_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/tests/clips")
endif()
