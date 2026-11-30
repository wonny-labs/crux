/* How a forked test child ends. */
#ifndef CRUX_TEST_CHILD_EXIT_H
#define CRUX_TEST_CHILD_EXIT_H

#include <unistd.h>

/* The coverage runtime writes the counts of a program from an exit-time hook, which _exit() skips.
 * It also has this function to write them at once. The declaration is weak, so that its address is
 * null in a build without coverage, such as the normal and sanitizer builds. */
/* NOLINTNEXTLINE(bugprone-reserved-identifier) */
extern void __gcov_dump(void) __attribute__((weak));

/* Ends the child at once, as _exit() does: no exit handler runs and no buffered output is written.
 * Use it in place of _exit(), also where a case ends the child to model a power cut. In a coverage
 * build it first writes the coverage counts, which changes nothing that the case can observe. */
static inline _Noreturn void crux_test_child_exit(int status)
{
    if (__gcov_dump != 0) {
        __gcov_dump();
    }
    _exit(status);
}

#endif
