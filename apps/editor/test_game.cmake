# Runs the tests that a game has for itself. Needs EDITOR, PROJECT, which is not
# changed, and DIRECTORY, a new directory.

file(REMOVE_RECURSE "${DIRECTORY}")
file(COPY "${PROJECT}/" DESTINATION "${DIRECTORY}")
# Runs tests with these parameters. Each run may only take so long, so those that
# were not reached are run by themselves.
function(run_tests parameters can_continue)
  execute_process(
    COMMAND "${EDITOR}" run test.run --project "${DIRECTORY}" --json
            "${parameters}"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "${parameters} could not run: ${output}${errors}")
  endif()
  string(JSON failed GET "${output}" failed_count)
  string(JSON passed GET "${output}" passed_count)
  string(JSON left LENGTH "${output}" not_run)
  if(NOT failed EQUAL 0 OR passed EQUAL 0 OR (left GREATER 0 AND NOT
                                                             can_continue))
    message(FATAL_ERROR "${parameters} failed: ${output}${errors}")
  endif()
  if(left GREATER 0)
    math(EXPR last "${left} - 1")
    foreach(index RANGE ${last})
      string(JSON name GET "${output}" not_run ${index})
      if(NOT name MATCHES "^(.+): (.+)$")
        message(FATAL_ERROR "Not the name of a test: ${name}")
      endif()
      run_tests("{\"file\": \"${CMAKE_MATCH_1}\", \"test\": \"${CMAKE_MATCH_2}\"}"
                FALSE)
    endforeach()
  endif()
endfunction()

run_tests("{}" TRUE)
