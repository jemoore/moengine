add_executable(moengine_editor_app editor_window.cc editor_window.h main.cc
                                   protocol_output.cc protocol_output.h)
set_target_properties(moengine_editor_app PROPERTIES OUTPUT_NAME moengine-editor)
target_link_libraries(
  moengine_editor_app PRIVATE moengine::editor moengine::editor_ui
                              moengine_options)
target_compile_definitions(moengine_editor_app
                           PRIVATE MOENGINE_VERSION="${PROJECT_VERSION}")
if(MSVC)
  target_sources(moengine_editor_app
                 PRIVATE "${PROJECT_SOURCE_DIR}/apps/windows.manifest")
endif()

# macOS has no Vulkan of its own.
if(APPLE)
  add_custom_command(
    TARGET moengine_editor_app
    POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${MOENGINE_MOLTENVK_LIBRARY}" "$<TARGET_FILE_DIR:moengine_editor_app>"
    VERBATIM)
endif()

if(MOENGINE_BUILD_TESTS)
  add_executable(moengine_protocol_output_test
                 protocol_output.cc protocol_output.h protocol_output_test.cc)
  target_link_libraries(moengine_protocol_output_test PRIVATE moengine::core
                                                              moengine_options)
  add_test(
    NAME apps.ProtocolOutput
    COMMAND
      "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:moengine_protocol_output_test>"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test_protocol_output.cmake")
  set_tests_properties(apps.ProtocolOutput PROPERTIES TIMEOUT 120)

  # Runs the program the way that an agent does.
  add_test(
    NAME apps.EditorSpeaksMcp
    COMMAND
      "${CMAKE_COMMAND}" "-DEDITOR=$<TARGET_FILE:moengine_editor_app>"
      "-DDIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test_project"
      "-DREQUESTS=${CMAKE_CURRENT_SOURCE_DIR}/test_requests.jsonl"
      "-DSTATE_REQUESTS=${CMAKE_CURRENT_SOURCE_DIR}/test_state_requests.jsonl" -P
      "${CMAKE_CURRENT_SOURCE_DIR}/test_editor.cmake")
  set_tests_properties(apps.EditorSpeaksMcp PROPERTIES TIMEOUT 120)

  add_dependencies(moengine_editor_app moengine_player_template)
  add_test(
    NAME apps.EditorExportsTheShowcase
    COMMAND
      "${CMAKE_COMMAND}" "-DEDITOR=$<TARGET_FILE:moengine_editor_app>"
      "-DPROJECT=${PROJECT_SOURCE_DIR}/tests/projects/feature_showcase"
      "-DDIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test_export" -P
      "${CMAKE_CURRENT_SOURCE_DIR}/test_export.cmake")
  set_tests_properties(apps.EditorExportsTheShowcase PROPERTIES TIMEOUT 600)

  # Sanitizers and measuring coverage make them take longer than one run of tests
  # may. The showcase covers the same parts of the engine in those builds.
  if(NOT MOENGINE_SANITIZERS AND NOT MOENGINE_COVERAGE)
    foreach(game IN ITEMS tetris skyball)
      add_test(
        NAME apps.Example.${game}
        COMMAND
          "${CMAKE_COMMAND}" "-DEDITOR=$<TARGET_FILE:moengine_editor_app>"
          "-DPROJECT=${PROJECT_SOURCE_DIR}/examples/${game}"
          "-DDIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/test_${game}" -P
          "${CMAKE_CURRENT_SOURCE_DIR}/test_game.cmake")
      set_tests_properties(apps.Example.${game} PROPERTIES TIMEOUT 900)
    endforeach()
  endif()
endif()
