moengine_add_module(
  editor_ui
  SOURCES
  src/asset_panel.cc
  src/console_panel.cc
  src/dialogs.cc
  src/editor_ui.cc
  src/export_form.cc
  src/game_panel.cc
  src/helper_lines.cc
  src/hierarchy_panel.cc
  src/imgui_host.cc
  src/inspector_panel.cc
  src/profiler_panel.cc
  src/source_panel.cc
  src/ui_commands.cc
  src/ui_context.cc
  src/value_editor.cc
  src/viewport_camera.cc
  src/viewport_panel.cc
  TESTS
  tests/asset_panel_test.cc
  tests/by_hand_test.cc
  tests/dialogs_test.cc
  tests/editor_ui_test.cc
  tests/game_panel_test.cc
  tests/imgui_host_test.cc
  tests/inspector_prefab_test.cc
  tests/profiler_panel_test.cc
  tests/source_panel_test.cc
  tests/viewport_test.cc
  DEPENDS
  moengine::assets
  moengine::core
  moengine::editor
  moengine::physics
  moengine::platform
  moengine::reflect
  moengine::renderer
  moengine::scene
  PRIVATE_DEPENDS
  imgui)

moengine_target_file(moengine_editor_ui RobotoFont
                     "${roboto_SOURCE_DIR}/Roboto-Regular.ttf")

if(MOENGINE_BUILD_TESTS)
  add_dependencies(moengine_editor_ui_tests moengine_player_template)
  target_link_libraries(moengine_editor_ui_tests
                        PRIVATE imgui moengine_renderer_test_support)
  # For temp_dir.h.
  target_include_directories(moengine_editor_ui_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
  target_compile_definitions(
    moengine_editor_ui_tests
    PRIVATE
      MOENGINE_TEMPLATES_DIRECTORY="${MOENGINE_TEMPLATES_DIRECTORY}"
      MOENGINE_SHOWCASE_DIRECTORY="${PROJECT_SOURCE_DIR}/tests/projects/feature_showcase"
  )
endif()
