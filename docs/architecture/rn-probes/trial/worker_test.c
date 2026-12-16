// Desktop only. The PS5 chat app must not run Hermes on a job worker.
#include <assert.h>
#include <stdio.h>
#include "phone_desktop.h"
#include "engine.h"

static int completed;
static void *run(void *arg) {
    char summary[TRIAL_SUMMARY_MAX + 1];
    assert(trial_run(summary, sizeof summary) == TRIAL_OK);
    return NULL;
}
static void done(void *result, int status, void *arg) {
    assert(status == PHONE_JOB_DONE);
    completed++;
}

int main(void) {
    desktop_start();
    for (int n = 1; n <= 50; n++) {
        assert(phone_job(run, NULL, done) > 0);
        assert(!desktop_wait_jobs(5000));
        desktop_advance(1);
        assert(completed == n);
    }
    desktop_stop();
    puts("50 Hermes worker runs passed");
}
