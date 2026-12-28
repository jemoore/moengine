add_subdirectory(core)
add_subdirectory(platform)
add_subdirectory(renderer)

# The engine as one target. Applications link this.
add_library(moengine INTERFACE)
add_library(moengine::moengine ALIAS moengine)
target_link_libraries(moengine INTERFACE moengine::core moengine::platform
                                         moengine::renderer)
