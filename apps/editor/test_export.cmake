# Exports the showcase, which contains every feature, and requires that the game
# was run successfully. Needs EDITOR, PROJECT and DIRECTORY, a new directory.

file(REMOVE_RECURSE "${DIRECTORY}")
file(MAKE_DIRECTORY "${DIRECTORY}")
execute_process(
  COMMAND "${EDITOR}" export --project "${PROJECT}" --out games
  WORKING_DIRECTORY "${DIRECTORY}"
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  RESULT_VARIABLE result)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "The export failed (${result}):\n${output}\n${errors}")
endif()
string(JSON tested GET "${output}" was_tested)
string(JSON archive GET "${output}" archive)
if(NOT tested)
  message(FATAL_ERROR "The exported game was not run:\n${output}")
endif()
# Relative to where the command ran, and not to the project.
string(FIND "${archive}" "/games/" position)
if(position EQUAL -1 OR NOT EXISTS "${archive}")
  message(FATAL_ERROR "There is no archive at ${archive}")
endif()

# A wrong platform is an error, also for the caller of the program.
execute_process(
  COMMAND "${EDITOR}" export --project "${PROJECT}" --platform amiga
  WORKING_DIRECTORY "${DIRECTORY}"
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  RESULT_VARIABLE result)
if(result EQUAL 0 OR NOT "${output}${errors}" MATCHES "no platform \"amiga\"")
  message(FATAL_ERROR "Expected an error, but got ${result}:\n${output}${errors}")
endif()
