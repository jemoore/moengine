# Links only the engine: nothing of the editor may be in an exported game.
add_executable(moengine_player main.cc)
set_target_properties(moengine_player PROPERTIES OUTPUT_NAME moengine-player)
target_link_libraries(moengine_player PRIVATE moengine::runtime moengine_options)
target_compile_definitions(moengine_player
                           PRIVATE MOENGINE_VERSION="${PROJECT_VERSION}")
if(MOENGINE_SANITIZERS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # Each export packs the player, which takes minutes with the hundreds of MB of
  # debug information. Reports still have the names of functions.
  target_link_options(moengine_player PRIVATE -Wl,--strip-debug)
  target_sources(
    moengine_player
    PRIVATE
      "${PROJECT_SOURCE_DIR}/engine/renderer/tests/sanitizer_suppressions.cc")
  if(MOENGINE_SANITIZERS MATCHES "address")
    target_sources(moengine_player PRIVATE keep_driver.cc)
    target_link_libraries(moengine_player PRIVATE ${CMAKE_DL_LIBS})
  endif()
endif()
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

# Names of functions are of no use to players, and take a third of the space.
if(APPLE)
  target_link_options(moengine_player PRIVATE "$<$<CONFIG:Release>:-Wl,-S,-x>")
elseif(NOT WIN32)
  target_link_options(moengine_player PRIVATE "$<$<CONFIG:Release>:-Wl,-s>")
endif()

# What the editor needs to export games for this platform: a directory with the
# player and what it needs, see editor/src/game_export.h. Those for the others
# come from other computers.
if(APPLE)
  set(platform "macos-arm64")
elseif(WIN32)
  set(platform "windows-x64")
else()
  set(platform "linux-x64")
endif()
set(MOENGINE_TEMPLATES_DIRECTORY "${PROJECT_BINARY_DIR}/apps/editor/templates"
    CACHE INTERNAL "")
set(template "${MOENGINE_TEMPLATES_DIRECTORY}/${platform}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/template.json" CONTENT
"{
  \"format\": \"moengine.template\",
  \"platform\": \"${platform}\",
  \"version\": \"${PROJECT_VERSION}\"
}
")
set(template_files "${CMAKE_CURRENT_BINARY_DIR}/template.json"
                   "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
                   "$<TARGET_FILE:moengine_player>")
if(APPLE)
  list(APPEND template_files "${MOENGINE_MOLTENVK_LIBRARY}")
endif()
add_custom_command(
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/template.stamp"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${template}"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${template_files} "${template}"
  COMMAND "${CMAKE_COMMAND}" -E touch
          "${CMAKE_CURRENT_BINARY_DIR}/template.stamp"
  DEPENDS moengine_player ${template_files}
  VERBATIM)
add_custom_target(moengine_player_template ALL
                  DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/template.stamp")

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
                                                       "The program contains \"")
  set_tests_properties(apps.PlayerHasNoEditor apps.EditorHasEditor
                       PROPERTIES TIMEOUT 120)
endif()
