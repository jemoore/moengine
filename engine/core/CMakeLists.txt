find_package(Threads REQUIRED)

moengine_add_module(
  core
  SOURCES
  src/check.cc
  src/file_system.cc
  src/job_system.cc
  src/json.cc
  src/log.cc
  src/math.cc
  src/status.cc
  src/suggest.cc
  src/uuid.cc
  TESTS
  tests/check_test.cc
  tests/file_system_test.cc
  tests/job_system_test.cc
  tests/json_test.cc
  tests/log_test.cc
  tests/math_test.cc
  tests/status_test.cc
  tests/suggest_test.cc
  tests/uuid_test.cc
  DEPENDS
  glm::glm
  nlohmann_json::nlohmann_json
  Threads::Threads)

# Every user of glm must see the same settings.
target_compile_definitions(moengine_core PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE
                                                GLM_FORCE_RADIANS)
