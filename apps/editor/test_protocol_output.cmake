execute_process(
  COMMAND "${PROGRAM}"
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  RESULT_VARIABLE result)
if(NOT result EQUAL 0
   OR NOT output STREQUAL "before message 1\nmessage 2\n"
   OR NOT errors MATCHES "noise.*noise")
  message(FATAL_ERROR "${result}\nOutput:\n${output}\nErrors:\n${errors}")
endif()
