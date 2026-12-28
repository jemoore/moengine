add_subdirectory(core)

# The engine as one target. Applications link this.
add_library(moengine INTERFACE)
add_library(moengine::moengine ALIAS moengine)
target_link_libraries(moengine INTERFACE moengine::core)
