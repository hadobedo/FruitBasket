// Desktop test for engine.h, and the small C caller that engine.mk links for the PS5 (make engine-link).
// Runs two trials (a fresh VM each), one more on its own thread (as from a job worker), then checks the summary limits.
#include "engine.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char worker_summary[256];
static void *worker(void *arg) {
    *(int *)arg = trial_run(worker_summary, sizeof worker_summary);
    return NULL;
}

int main(void) {
    char s[512];
    for (int i = 0; i < 2; i++) {
        memset(s, 'x', sizeof s);
        int rc = trial_run(s, sizeof s);
        printf("run %d: rc=%d len=%zu \"%s\"\n", i + 1, rc, strlen(s), s);
        CHECK(rc == TRIAL_OK);
        CHECK(strlen(s) <= TRIAL_SUMMARY_MAX);
        CHECK(strncmp(s, "hermes ok ", 10) == 0);
    }
    pthread_t th;
    int wrc = -1;
    CHECK(pthread_create(&th, NULL, worker, &wrc) == 0 && pthread_join(th, NULL) == 0);
    printf("worker: rc=%d \"%s\"\n", wrc, worker_summary);
    CHECK(wrc == TRIAL_OK);
    char small[16];
    memset(small, 'x', sizeof small);
    CHECK(trial_run(small, sizeof small) == TRIAL_OK);
    CHECK(strlen(small) == sizeof small - 1);
    char one = 'x';
    CHECK(trial_run(&one, 1) == TRIAL_OK && one == 0);
    CHECK(trial_run(NULL, 10) == TRIAL_E_ARGS);
    CHECK(trial_run(s, 0) == TRIAL_E_ARGS);
    printf("%s\n", fails ? "engine_test: FAILED" : "engine_test: ok");
    return fails != 0;
}
