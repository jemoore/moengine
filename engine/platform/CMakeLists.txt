moengine_add_module(
  platform
  SOURCES
  src/executable.cc
  src/glfw_input.cc
  src/input.cc
  src/input_types.cc
  src/local_socket.cc
  src/message_box.cc
  src/program.cc
  src/user_directory.cc
  src/window.cc
  TESTS
  tests/executable_test.cc
  tests/glfw_input_test.cc
  tests/input_test.cc
  tests/local_socket_test.cc
  tests/program_test.cc
  tests/user_directory_test.cc
  DEPENDS
  moengine::core
  PRIVATE_DEPENDS
  glfw
  Vulkan::Headers)

# GLFW would include OpenGL, which need not be installed.
target_compile_definitions(moengine_platform PRIVATE GLFW_INCLUDE_NONE)

if(WIN32)
  target_link_libraries(moengine_platform PRIVATE ws2_32)
endif()

if(APPLE)
  target_link_libraries(moengine_platform PRIVATE "-framework CoreFoundation")
endif()

if(MOENGINE_BUILD_TESTS)
  # For its constants.
  target_link_libraries(moengine_platform_tests PRIVATE glfw)
  # For temp_dir.h.
  target_include_directories(moengine_platform_tests
                             PRIVATE "${PROJECT_SOURCE_DIR}/engine/core/tests")
  target_compile_definitions(moengine_platform_tests PRIVATE
    GLFW_INCLUDE_NONE
    MOENGINE_CMAKE="${CMAKE_COMMAND}"
    MOENGINE_ARGUMENT_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/tests/check_argument.cmake")
endif()
