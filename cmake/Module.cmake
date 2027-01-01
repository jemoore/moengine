# Seconds for a test program to list its tests, which happens during the build.
# CMake's default of 5 is not enough when a CI machine is overloaded.
set(MOENGINE_DISCOVERY_TIMEOUT 60)

# moengine_add_module(<name> SOURCES ... [TESTS ...] [DEPENDS ...]
#                     [PRIVATE_DEPENDS ...])
#
# Defines the static library moengine_<name> (alias moengine::<name>) and, when
# tests are enabled, the test program moengine_<name>_tests.
function(moengine_add_module name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" ""
                        "SOURCES;TESTS;DEPENDS;PRIVATE_DEPENDS")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "Unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
  endif()

  set(target moengine_${name})
  add_library(${target} STATIC ${arg_SOURCES})
  add_library(moengine::${name} ALIAS ${target})
  target_include_directories(
    ${target}
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(
    ${target}
    PUBLIC ${arg_DEPENDS}
    PRIVATE ${arg_PRIVATE_DEPENDS} moengine_options)

  if(MOENGINE_BUILD_TESTS AND arg_TESTS)
    add_executable(${target}_tests ${arg_TESTS})
    target_link_libraries(${target}_tests PRIVATE ${target} moengine_options
                                                  GTest::gmock_main)
    # Tests may use the module's internal headers.
    target_include_directories(${target}_tests
                               PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    # Only to notice tests that hang. Those that export and run games take minutes
    # with the thread sanitizer and software rendering on busy CI machines.
    gtest_discover_tests(
      ${target}_tests
      TEST_PREFIX "${name}."
      DISCOVERY_TIMEOUT ${MOENGINE_DISCOVERY_TIMEOUT}
      PROPERTIES TIMEOUT 600)
  endif()
endfunction()
