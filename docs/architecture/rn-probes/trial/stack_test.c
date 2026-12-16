// Desktop only. Isolate every runtime in a child so a failed trial cannot stop the sweep.
#include "engine.h"
#include <pthread.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
static void *probe(void *arg) {
    char summary[TRIAL_SUMMARY_MAX + 1];
    for (int i = 0; i < 10; i++)
        if (trial_run(summary, sizeof summary)) return arg;
    return NULL;
}
int main(void) {
    struct rlimit zero = {0, 0};
    if (setrlimit(RLIMIT_CORE, &zero)) return 1;
    int failures = 0;
    for (int kb = 64; kb <= 2048; kb *= 2) {
        pid_t pid = fork();
        if (pid < 0) return 1;
        if (!pid) {
            pthread_attr_t attr;
            pthread_t thread;
            void *result;
            if (pthread_attr_init(&attr) || pthread_attr_setstacksize(&attr, kb * 1024) ||
                pthread_create(&thread, &attr, probe, &kb) || pthread_join(thread, &result)) _exit(2);
            _exit(result != NULL);
        }
        int status;
        if (waitpid(pid, &status, 0) != pid) return 1;
        printf("%d KiB: %s %d\n", kb, WIFSIGNALED(status) ? "signal" : "exit",
               WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        failures += status != 0;
    }
    return failures != 0;
}
