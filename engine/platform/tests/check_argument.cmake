# For program_test.cc: fails unless ACTUAL has LENGTH bytes. A shell or wrong
# quotes would change the length of the texts there.
string(LENGTH "${ACTUAL}" length)
if(NOT length EQUAL LENGTH)
  message(FATAL_ERROR "Got ${ACTUAL}")
endif()
