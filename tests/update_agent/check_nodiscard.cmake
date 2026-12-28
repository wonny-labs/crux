# SPDX-License-Identifier: Apache-2.0
# A script run with `cmake -P` has no project, so it sets the policies of the CI's CMake itself.
cmake_minimum_required(VERSION 3.28)

# Runs the C compiler on probe/nodiscard_probe.c with -Werror=unused-result. The probe ignores the
# results of crux_update_begin(), crux_update_reset_prepare() and crux_update_previous_verify(), so
# the compile must fail, and the output must name the attribute: a header that does not compile, or a typo in the probe, would fail
# it too. The service header's probe (probe/service_nodiscard_probe.c) ignores the result of each
# function in FUNCTIONS, and the output must name each of them in an error for an ignored result.
#
# Input: -DC_COMPILER=<cc> -DINCLUDE_DIR=<update_agent/include> -DIMAGE_STATE_INCLUDE_DIR=<...>
#        -DPROBE=<probe source> [-DDEFINITION=<name=value>] [-DFUNCTIONS=<name,name...>]
foreach(variable IN ITEMS C_COMPILER INCLUDE_DIR IMAGE_STATE_INCLUDE_DIR PROBE)
    if(NOT DEFINED ${variable})
        message(FATAL_ERROR "${variable} is required")
    endif()
endforeach()
set(definition)
if(DEFINED DEFINITION)
    set(definition "-D${DEFINITION}")
endif()
if(NOT DEFINED FUNCTIONS)
    set(FUNCTIONS crux_update_begin,crux_update_reset_prepare,crux_update_previous_verify)
endif()
string(REPLACE "," ";" functions "${FUNCTIONS}")
execute_process(
    COMMAND "${C_COMPILER}" -std=c17 -fsyntax-only -Werror=unused-result ${definition}
        "-I${INCLUDE_DIR}" "-I${IMAGE_STATE_INCLUDE_DIR}" "${PROBE}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
if(status EQUAL 0)
    message(FATAL_ERROR "an ignored result did not fail the build: ${FUNCTIONS}")
endif()
if(NOT output MATCHES "warn_unused_result")
    message(FATAL_ERROR "the probe failed for another reason:\n${output}")
endif()
foreach(function IN LISTS functions)
    # GCC names the function in the message, Clang shows the source line below it.
    if(NOT output MATCHES "warn_unused_result[^\n]*\n[^\n]*${function} *\\(" AND
       NOT output MATCHES "${function}[^\n]*warn_unused_result")
        message(FATAL_ERROR "no error for the ignored result of ${function}:\n${output}")
    endif()
endforeach()
message(STATUS "an ignored result fails the build with the attribute named")
