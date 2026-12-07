/* Host test targets rely on assert(). A Release build defines NDEBUG, which turns assert() into
 * a no-op, so test targets add -UNDEBUG. This target is built with -DNDEBUG and then the same
 * -UNDEBUG, and checks that a false assertion still aborts. */
#include <assert.h>
#include <signal.h>
#include <stdio.h>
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
        int deliberately_false = 0;
        (void)deliberately_false; /* keeps -Werror quiet if assert() is compiled out */
        assert(deliberately_false);
        _exit(0);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid) {
        perror("waitpid");
        return 2;
    }
    if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGABRT) {
        fputs("assert() did not abort: NDEBUG reached a test target\n", stderr);
        return 1;
    }
    return 0;
}
