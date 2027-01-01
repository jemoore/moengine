moengine_add_module(
  editor
  SOURCES
  src/archive.cc
  src/asset_commands.cc
  src/asset_files.cc
  src/asset_meta.cc
  src/asset_pipeline.cc
  src/asset_watcher.cc
  src/command_registry.cc
  src/edit_commands.cc
  src/editor.cc
  src/editor_session.cc
  src/engine_commands.cc
  src/engine_importers.cc
  src/environment_builder.cc
  src/environment_importer.cc
  src/export_commands.cc
  src/game_export.cc
  src/game_files.cc
  src/gltf_importer.cc
  src/hdr_image.cc
  src/http.cc
  src/icons.cc
  src/image.cc
  src/importer.cc
  src/log_history.cc
  src/lua_strings.cc
  src/made_files.cc
  src/material_importer.cc
  src/mcp_endpoint.cc
  src/mcp_server.cc
  src/md5.cc
  src/mesh_builder.cc
  src/original_importers.cc
  src/play_commands.cc
  src/play_mode.cc
  src/play_support.cc
  src/poly_haven.cc
  src/prefab_commands.cc
  src/project.cc
  src/project_commands.cc
  src/recovery.cc
  src/scene_commands.cc
  src/scene_editor.cc
  src/scene_edits.cc
  src/scene_queries.cc
  src/script_commands.cc
  src/shape.cc
  src/shape_importer.cc
  src/signing.cc
  src/sound.cc
  src/test_commands.cc
  src/texture_builder.cc
  src/texture_importer.cc
  src/windows_resources.cc
  src/view_commands.cc
  TESTS
  tests/archive_test.cc
  tests/asset_commands_test.cc
  tests/asset_meta_test.cc
  tests/asset_pipeline_test.cc
  tests/asset_watcher_test.cc
  tests/commands_test.cc
  tests/compatibility_test.cc
  tests/editor_test.cc
  tests/environment_test.cc
  tests/every_tool_test.cc
  tests/engine_commands_test.cc
  tests/export_commands_test.cc
  tests/feature_showcase_test.cc
  tests/game_files_test.cc
  tests/gltf_importer_test.cc
  tests/gltf_samples_picture_test.cc
  tests/gltf_samples_test.cc
  tests/hdr_image_test.cc
  tests/icons_test.cc
  tests/image_files.cc
  tests/image_test.cc
  tests/importer_test.cc
  tests/material_importer_test.cc
  tests/mcp_endpoint_test.cc
  tests/mcp_server_test.cc
  tests/mesh_builder_test.cc
  tests/original_importers_test.cc
  tests/play_commands_test.cc
  tests/poly_haven_test.cc
  tests/project_test.cc
  tests/recovery_test.cc
  tests/shape_test.cc
  tests/signing_test.cc
  tests/sound_test.cc
  tests/test_commands_test.cc
  tests/texture_builder_test.cc
  tests/texture_importer_test.cc
  tests/windows_resources_test.cc
  DEPENDS
  moengine::assets
  moengine::audio
  moengine::core
  moengine::reflect
  moengine::renderer
  moengine::runtime
  moengine::scene
  moengine::script
  moengine::ui
  PRIVATE_DEPENDS
  fastgltf::fastgltf
  mikktspace
  stb)

# What agents can read about the engine.
moengine_target_file(moengine_editor Guide
                     "${PROJECT_SOURCE_DIR}/docs/reference/guide.md")
moengine_target_file(moengine_editor LuaReference
                     "${PROJECT_SOURCE_DIR}/docs/reference/lua.md")
moengine_target_file(moengine_editor WindowsManifest
                     "${PROJECT_SOURCE_DIR}/apps/windows.manifest")
target_compile_definitions(moengine_editor
                           PRIVATE MOENGINE_VERSION="${PROJECT_VERSION}")

if(MOENGINE_BUILD_TESTS)
  add_executable(moengine_play tests/play_main.cc)
  target_link_libraries(
    moengine_play PRIVATE moengine::editor moengine_renderer_test_support
                          moengine_options)

  target_link_libraries(moengine_editor_tests
                        PRIVATE stb moengine_renderer_test_support)
  add_dependencies(moengine_editor_tests moengine_player_template)
  # For temp_dir.h.
  target_include_directories(moengine_editor_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
  target_compile_definitions(
    moengine_editor_tests
    PRIVATE
      MOENGINE_GLTF_SAMPLES_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/tests/gltf_samples"
      MOENGINE_SHOWCASE_DIRECTORY="${PROJECT_SOURCE_DIR}/tests/projects/feature_showcase"
      MOENGINE_CLIPS_DIRECTORY="${PROJECT_SOURCE_DIR}/engine/audio/tests/clips"
      MOENGINE_FONTS_DIRECTORY="${roboto_SOURCE_DIR}"
      MOENGINE_VERSION="${PROJECT_VERSION}"
      MOENGINE_REFERENCE_DIRECTORY="${PROJECT_SOURCE_DIR}/docs/reference"
      MOENGINE_CMAKE="${CMAKE_COMMAND}"
      MOENGINE_TEMPLATES_DIRECTORY="${MOENGINE_TEMPLATES_DIRECTORY}"
  )
endif()

# Without optimization, importing one HDRI would take minutes, and compressing an
# exported game or making a tune some seconds.
if(NOT MSVC)
  set_source_files_properties(src/environment_builder.cc src/image.cc src/sound.cc
                              PROPERTIES COMPILE_OPTIONS -O2)
endif()
