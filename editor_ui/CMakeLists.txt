moengine_add_module(
  editor_ui
  SOURCES
  src/imgui_host.cc
  TESTS
  tests/imgui_host_test.cc
  DEPENDS
  moengine::core
  moengine::editor
  moengine::platform
  moengine::renderer
  PRIVATE_DEPENDS
  imgui)

moengine_target_file(moengine_editor_ui RobotoFont
                     "${roboto_SOURCE_DIR}/Roboto-Regular.ttf")

if(MOENGINE_BUILD_TESTS)
  target_link_libraries(moengine_editor_ui_tests
                        PRIVATE imgui moengine_renderer_test_support)
endif()
