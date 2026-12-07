/* Host test targets rely on assert(). A Release build defines NDEBUG, which turns assert() into
 * a no-op, so test targets add -UNDEBUG. This target is built with -DNDEBUG and then the same
 * -UNDEBUG, and checks that a false assertion still aborts. */
#include "../child_exit/child_exit.h"

#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        return 2;
    }
    if (pid == 0) {
        struct rlimit limit = {0, 0};
        if (setrlimit(RLIMIT_CORE, &limit) != 0) {
            perror("setrlimit(RLIMIT_CORE)");
            crux_test_child_exit(3);
        }
        int deliberately_false = 0;
        (void)deliberately_false; /* keeps -Werror quiet if assert() is compiled out */
        /* The child's "Assertion failed" message on stderr is expected. */
        assert(deliberately_false);
        crux_test_child_exit(0);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid) {
        perror("waitpid");
        return 2;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 3) {
        fputs("setrlimit(RLIMIT_CORE) failed in the child, so assert() did not run\n", stderr);
        return 2;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
        fprintf(stderr, "child exited with status %d before assert() ran\n", WEXITSTATUS(status));
        return 2;
    }
    if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGABRT) {
        fputs("assert() did not abort: NDEBUG reached a test target\n", stderr);
        return 1;
    }
    return 0;
}
