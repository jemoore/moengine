# Runs the editor with requests of an agent, and then as a command. See
# CMakeLists.txt.
file(REMOVE_RECURSE "${DIRECTORY}")
file(WRITE "${DIRECTORY}/project.json"
     "{\"format\": \"moengine.project\", \"name\": \"Test\"}")

execute_process(
  COMMAND "${EDITOR}" --headless --mcp --project "${DIRECTORY}"
  INPUT_FILE "${REQUESTS}"
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  RESULT_VARIABLE result
  ENCODING UTF8)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "The editor failed: ${result}\n${errors}")
endif()
if(output MATCHES "\r")
  message(FATAL_ERROR "The ends of lines were changed")
endif()
# Five answers, each on its own line, and nothing else.
string(REGEX MATCHALL "[^\n]*\n" lines "${output}")
list(LENGTH lines count)
if(NOT count EQUAL 5)
  message(FATAL_ERROR "Expected 5 lines, not ${count}:\n${output}")
endif()
foreach(id RANGE 1 5)
  math(EXPR index "${id} - 1")
  list(GET lines ${index} line)
  string(JSON actual ERROR_VARIABLE error GET "${line}" id)
  if(NOT actual EQUAL id)
    message(FATAL_ERROR "Expected answer ${id}: ${line}")
  endif()
endforeach()

execute_process(
  COMMAND "${EDITOR}" run scene.query --project "${DIRECTORY}" --scene
          scenes/main.scene.json --json "{\"name\": \"caf\"}"
  OUTPUT_VARIABLE output
  RESULT_VARIABLE result
  ENCODING UTF8)
string(JSON name ERROR_VARIABLE error GET "${output}" entities 0 name)
if(NOT result EQUAL 0 OR NOT name STREQUAL "Café")
  message(FATAL_ERROR "The entity was not saved: ${output}")
endif()

# An edit is saved.
execute_process(
  COMMAND "${EDITOR}" run entity.create --project "${DIRECTORY}" --scene
          scenes/main.scene.json --json "{\"name\": \"second\"}"
  OUTPUT_VARIABLE output
  RESULT_VARIABLE result)
file(READ "${DIRECTORY}/scenes/main.scene.json" scene)
if(NOT result EQUAL 0 OR NOT scene MATCHES "second")
  message(FATAL_ERROR "The edit was not saved: ${output}")
endif()

# Agents begin in the first scene, as after project.open.
file(WRITE "${DIRECTORY}/project.json"
     "{\"format\": \"moengine.project\", \"name\": \"Test\", "
     "\"start_scene\": \"scenes/main.scene.json\"}")
execute_process(
  COMMAND "${EDITOR}" --headless --mcp --project "${DIRECTORY}"
  INPUT_FILE "${STATE_REQUESTS}"
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  RESULT_VARIABLE result
  ENCODING UTF8)
if(NOT result EQUAL 0 OR NOT output MATCHES "scenes/main.scene.json")
  message(FATAL_ERROR "The first scene is not open: ${output}${errors}")
endif()

# The agent has left without saving, so the next one can restore its changes.
file(GLOB copies RELATIVE "${DIRECTORY}/.moengine/recovery"
     "${DIRECTORY}/.moengine/recovery/*.json")
list(LENGTH copies count)
if(NOT count EQUAL 1)
  message(FATAL_ERROR "Expected one recovery copy, not ${count}")
endif()
string(REPLACE ".json" "" copy "${copies}")
execute_process(
  COMMAND "${EDITOR}" run scene.state --project "${DIRECTORY}"
  OUTPUT_VARIABLE output
  RESULT_VARIABLE result)
string(JSON listed ERROR_VARIABLE error GET "${output}" recovery_copies 0 copy)
if(NOT result EQUAL 0 OR NOT listed STREQUAL copy)
  message(FATAL_ERROR "The copy ${copy} is not listed: ${output}")
endif()

# Without a project, one can be created.
file(REMOVE_RECURSE "${DIRECTORY}_new")
execute_process(
  COMMAND "${EDITOR}" run project.create --json
          "{\"name\": \"New\", \"directory\": \"${DIRECTORY}_new\"}"
  WORKING_DIRECTORY "${DIRECTORY}/scenes"
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  RESULT_VARIABLE result)
if(NOT result EQUAL 0 OR NOT EXISTS "${DIRECTORY}_new/project.json")
  message(FATAL_ERROR "The project was not created: ${output}${errors}")
endif()

foreach(arguments IN ITEMS "--mcp" "--headless" "--frames;x" "run" "run;scene.stat" "--wrong"
                           "run;scene.state;--project;${DIRECTORY}/none"
                           "run;scene.state;--project;${DIRECTORY};--json;{")
  execute_process(
    COMMAND "${EDITOR}" ${arguments}
    WORKING_DIRECTORY "${DIRECTORY}"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
  if(result EQUAL 0 OR NOT output STREQUAL "" OR errors STREQUAL "")
    message(FATAL_ERROR "Expected an error for: ${arguments}")
  endif()
endforeach()
