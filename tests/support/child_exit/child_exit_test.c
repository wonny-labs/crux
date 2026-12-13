/* crux_test_child_exit() ends a forked child as _exit() does: with the status, without exit
 * handlers and without flushing buffered output. check.cmake looks at the coverage counts. */
#include "child_exit.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static void report_exit_handler(void)
{
    (void)!write(STDOUT_FILENO, "exit handler", 12);
}

static void child(int report)
{
    static char buffer[BUFSIZ];
    assert(dup2(report, STDOUT_FILENO) == STDOUT_FILENO);
    assert(setvbuf(stdout, buffer, _IOFBF, sizeof(buffer)) == 0);
    assert(atexit(report_exit_handler) == 0);
    assert(fputs("buffered output", stdout) >= 0);
    crux_test_child_exit(7);
}

int main(void)
{
    int report[2];
    assert(pipe(report) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(close(report[0]) == 0);
        child(report[1]);
        abort();
    }
    assert(close(report[1]) == 0);
    char byte;
    assert(read(report[0], &byte, 1) == 0);
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 7);
    /* This process writes no coverage counts, so any that exist are the child's. */
    _exit(0);
}
