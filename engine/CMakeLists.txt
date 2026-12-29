add_subdirectory(core)
add_subdirectory(platform)
add_subdirectory(reflect)
add_subdirectory(scene)
add_subdirectory(assets)
add_subdirectory(renderer)
add_subdirectory(physics)
add_subdirectory(audio)
add_subdirectory(ui)
add_subdirectory(script)
add_subdirectory(runtime)

# The engine as one target. Applications link this.
add_library(moengine INTERFACE)
add_library(moengine::moengine ALIAS moengine)
target_link_libraries(
  moengine
  INTERFACE moengine::core moengine::platform moengine::reflect moengine::scene
            moengine::assets moengine::renderer moengine::physics
            moengine::audio moengine::ui moengine::script
            moengine::runtime)
