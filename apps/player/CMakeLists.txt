# Links only the engine: nothing of the editor may be in an exported game.
add_executable(moengine_player main.cc)
set_target_properties(moengine_player PROPERTIES OUTPUT_NAME moengine-player)
target_link_libraries(moengine_player PRIVATE moengine::runtime moengine_options)
if(WIN32)
  # Without a console window, but with the usual main function.
  set_target_properties(moengine_player PROPERTIES WIN32_EXECUTABLE ON)
  if(MSVC)
    target_link_options(moengine_player PRIVATE /ENTRY:mainCRTStartup)
  endif()
elseif(NOT APPLE)
  # Older distributions have older versions of these.
  target_link_options(moengine_player PRIVATE -static-libgcc -static-libstdc++)
endif()

if(MOENGINE_BUILD_TESTS)
  # Without a game beside it, it has to say so, and end.
  add_test(NAME apps.PlayerNeedsAPackage COMMAND moengine_player --frames 1)
  set_tests_properties(
    apps.PlayerNeedsAPackage
    PROPERTIES TIMEOUT 120 PASS_REGULAR_EXPRESSION
                           "game.mopak: cannot open the package")

  add_test(
    NAME apps.PlayerHasNoEditor
    COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:moengine_player>" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/check_no_editor.cmake")
  # Shows that the check finds something.
  add_test(
    NAME apps.EditorHasEditor
    COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:moengine_editor_app>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_editor.cmake")
  set_tests_properties(apps.EditorHasEditor PROPERTIES PASS_REGULAR_EXPRESSION
                                                       "contains \"ImGui\"")
  set_tests_properties(apps.PlayerHasNoEditor apps.EditorHasEditor
                       PROPERTIES TIMEOUT 120)
endif()
