# Runs the child exit test. In a coverage build it also requires the coverage counts that only the
# forked child can have written, because the parent ends with _exit().
string(REGEX REPLACE "\\.o$" ".gcda" counts "${OBJECT}")
file(REMOVE "${counts}")
execute_process(COMMAND "${PROGRAM}" RESULT_VARIABLE result)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "The child exit test failed: ${result}")
endif()
if(COVERAGE AND NOT EXISTS "${counts}")
    message(FATAL_ERROR "The forked child wrote no coverage counts: ${counts}")
endif()
