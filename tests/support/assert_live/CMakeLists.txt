# -DNDEBUG copies what a Release build passes; this target checks that -UNDEBUG keeps assert() live.
add_executable(crux_test_assert_live assert_live_test.c)
target_compile_features(crux_test_assert_live PRIVATE c_std_17)
target_compile_definitions(crux_test_assert_live PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(crux_test_assert_live PRIVATE -Wall -Wextra -Wpedantic -Werror -DNDEBUG -UNDEBUG)
add_test(NAME TestSupport.assert_live COMMAND crux_test_assert_live)
set_tests_properties(TestSupport.assert_live PROPERTIES TIMEOUT 10)
