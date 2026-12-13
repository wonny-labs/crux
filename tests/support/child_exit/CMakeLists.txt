add_executable(crux_test_child_exit child_exit_test.c)
target_compile_features(crux_test_child_exit PRIVATE c_std_17)
target_compile_definitions(crux_test_child_exit PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(crux_test_child_exit PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
if(CMAKE_C_FLAGS MATCHES "--coverage")
    set(coverage ON)
else()
    set(coverage OFF)
endif()
add_test(NAME TestSupport.child_exit
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:crux_test_child_exit>
        -DOBJECT=$<TARGET_OBJECTS:crux_test_child_exit> -DCOVERAGE=${coverage}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check.cmake)
set_tests_properties(TestSupport.child_exit PROPERTIES TIMEOUT 10)
