// phone_job and app_stop (sdk/runtime/jobs.h) with real threads: work on a worker, done on the main loop only, bounded
// table, cancellation (queued, running, finished, by owner), and the stop order: no new jobs, every done, then app_stop.
// Built by tests/jobs_test.py in several ways (-DNO_APP_STOP: an app without app_stop; -DPHONE_JOB_WORKERS=2).
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "phone.h"


static char last_log[256];
void phone_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof last_log, fmt, ap); va_end(ap);
}
#include "jobs.h"

static pthread_t main_thread;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int gate_open, entered, ran[64], cancelled_seen[64];
static int done_n, done_ids[64], done_status[64], done_on_main = 1;
static void *done_result[64];

static void sleep_ms(int ms) { struct timespec t = {0, ms * 1000000L}; nanosleep(&t, NULL); }
static void open_gate(void) { pthread_mutex_lock(&mu); gate_open = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); }
static void wait_entered(int n) {   // until n gated jobs are inside their work
    for (int i = 0; i < 2000; i++) { pthread_mutex_lock(&mu); int e = entered; pthread_mutex_unlock(&mu); if (e >= n) return; sleep_ms(1); }
    assert(!"a job never started");
}
static int deliver_until(int n) {   // the main loop: deliver until n done callbacks in all
    for (int i = 0; i < 2000 && done_n < n; i++) { if (!jobs_deliver(PHONE_JOB_PER_PASS)) sleep_ms(1); }
    return done_n;
}

static void *quick(void *arg) {   // returns arg * 10 (as an int in a pointer)
    intptr_t k = (intptr_t)arg; assert(!pthread_equal(pthread_self(), main_thread));
    pthread_mutex_lock(&mu); ran[k]++; pthread_mutex_unlock(&mu);
    return (void *)(k * 10);
}
static void *gated(void *arg) {   // waits for the gate (or a cancel), says whether it saw the cancel
    intptr_t k = (intptr_t)arg;
    pthread_mutex_lock(&mu); entered++; ran[k]++;
    while (!gate_open && !phone_job_cancelled()) { pthread_mutex_unlock(&mu); sleep_ms(1); pthread_mutex_lock(&mu); }
    cancelled_seen[k] = phone_job_cancelled();
    pthread_mutex_unlock(&mu);
    return (void *)(k * 10);
}
static void *stuck(void *arg) {   // ignores cancels until the gate opens
    (void)arg; pthread_mutex_lock(&mu); entered++; while (!gate_open) pthread_cond_wait(&cv, &mu); pthread_mutex_unlock(&mu);
    return NULL;
}
static void on_done(void *result, int status, void *arg) {
    if (!pthread_equal(pthread_self(), main_thread)) done_on_main = 0;
    done_ids[done_n] = (int)(intptr_t)arg; done_status[done_n] = status; done_result[done_n] = result; done_n++;
}
static int chained = -100;
static void *nop(void *arg) { return arg; }
static void on_done_chain(void *result, int status, void *arg) {   // starts another job from done (its slot is free)
    on_done(result, status, arg); chained = phone_job(nop, (void *)(intptr_t)63, on_done);
}

#ifndef NO_APP_STOP
static int stops, stop_saw_done, stop_job;
void app_stop(void) {
    assert(pthread_equal(pthread_self(), main_thread));
    stops++; stop_saw_done = done_n; stop_job = phone_job(quick, (void *)1, on_done);
}
#endif
static void reset(void) {
    while (jobs_deliver(PHONE_JOBS_MAX)) {}
    assert(phone_jobs_pending(-1) == 0);
    gate_open = 0; entered = 0; done_n = 0; memset(ran, 0, sizeof ran); memset(cancelled_seen, 0, sizeof cancelled_seen);
}

static void test_basic(void) {
    assert(phone_job(NULL, NULL, on_done) == PHONE_JOB_BAD);
    int a = phone_job(quick, (void *)1, on_done), b = phone_job(quick, (void *)2, on_done), c = phone_job(quick, (void *)3, NULL);
    assert(a > 0 && b > a && c > b);
    assert(deliver_until(2) == 2);
    while (phone_jobs_pending(-1)) jobs_deliver(1), sleep_ms(1);   // (c has no done: it's still delivered, silently)
    assert(done_on_main && (PHONE_JOB_WORKERS > 1 || (done_ids[0] == 1 && done_ids[1] == 2)));   // one worker: in order
    assert(done_status[0] == PHONE_JOB_DONE && done_status[1] == PHONE_JOB_DONE && done_result[0] == (void *)(intptr_t)(done_ids[0] * 10));
    assert(ran[3] == 1 && done_n == 2);
    assert(phone_job_cancel(a) == -1);   // delivered: unknown now
    reset();
}
static void test_bounded(void) {
    int ids[PHONE_JOBS_MAX];
    ids[0] = phone_job(gated, (void *)0, on_done);
    wait_entered(1);   // the worker holds job 0; the rest wait
    for (int i = 1; i < PHONE_JOBS_MAX; i++) assert((ids[i] = phone_job(quick, (void *)(intptr_t)i, on_done)) > 0);
    assert(phone_job(quick, (void *)40, on_done) == PHONE_JOB_BUSY);
    assert(phone_jobs_pending(-1) == PHONE_JOBS_MAX && ran[40] == 0);
    open_gate();
    for (int i = 0; i < 2000 && phone_jobs_pending(-1) && done_n == 0; i++) {   // all finish, none delivered yet: still full
        pthread_mutex_lock(&mu); int r = 0; for (int k = 1; k < PHONE_JOBS_MAX; k++) r += ran[k]; pthread_mutex_unlock(&mu);
        if (r == PHONE_JOBS_MAX - 1) break; sleep_ms(1);
    }
    sleep_ms(5);
    assert(phone_job(quick, (void *)40, on_done) == PHONE_JOB_BUSY);   // finished but not delivered still count
    assert(jobs_deliver(3) == 3 && done_n == 3);                        // a few per pass
    if (PHONE_JOB_WORKERS == 1) assert(done_ids[0] == 0 && done_ids[1] == 1 && done_ids[2] == 2);   // in order
    assert(phone_job(quick, (void *)40, on_done) > 0);                 // room again
    deliver_until(PHONE_JOBS_MAX + 1);
    assert(done_n == PHONE_JOBS_MAX + 1 && done_ids[PHONE_JOBS_MAX] == 40 && done_on_main);
    reset();
}
static void test_cancel(void) {
    int run = phone_job_for(7, gated, (void *)1, on_done);
    for (int w = 1; w < PHONE_JOB_WORKERS; w++) phone_job_for(9, gated, (void *)(intptr_t)(10 + w), on_done);   // every worker busy
    wait_entered(PHONE_JOB_WORKERS);
    int queued = phone_job_for(7, quick, (void *)2, on_done), other = phone_job_for(8, quick, (void *)3, on_done);
    int mine = phone_job(quick, (void *)4, on_done);
    assert(phone_jobs_pending(7) == 2 && phone_jobs_pending(8) == 1 && phone_jobs_pending(-1) == 4 + PHONE_JOB_WORKERS - 1);
    assert(phone_job_cancel_owner(0) == 0);       // owner 0 is nobody
    assert(phone_job_cancel_owner(7) == 2);       // the running one and the queued one
    assert(phone_job_cancel_owner(7) == 0);       // (not twice)
    open_gate();   // (the other workers' blockers)
    deliver_until(4 + PHONE_JOB_WORKERS - 1);
    assert(done_n == 4 + PHONE_JOB_WORKERS - 1 && done_on_main);
    // the queued one first: it finished at the cancel, without running; arg comes back to free
    assert(done_ids[0] == 2 && done_status[0] == PHONE_JOB_CANCELLED && done_result[0] == NULL && ran[2] == 0);
    // the running one saw it, returned, and its result still comes (to free), marked cancelled
    int k = 1; while (done_ids[k] != 1) k++;
    assert(done_status[k] == PHONE_JOB_CANCELLED && done_result[k] == (void *)10 && cancelled_seen[1] == 1);
    for (int i = 1; i < done_n; i++) if (done_ids[i] != 1) assert(done_status[i] == PHONE_JOB_DONE);
    assert(phone_job_cancel(queued) == -1 && phone_job_cancel(run) == -1 && phone_job_cancel(other) == -1 && phone_job_cancel(mine) == -1);
    assert(phone_job_cancel(0) == -1 && phone_job_cancel(-5) == -1);
    reset();

    // finished, not delivered yet: cancelling still turns it into PHONE_JOB_CANCELLED (a page the player left)
    int f = phone_job(quick, (void *)5, on_done);
    for (int i = 0; i < 2000; i++) { pthread_mutex_lock(&mu); int r = ran[5]; pthread_mutex_unlock(&mu); if (r) break; sleep_ms(1); }
    sleep_ms(5);
    assert(phone_job_cancel(f) == 0);
    deliver_until(1);
    assert(done_n == 1 && done_status[0] == PHONE_JOB_CANCELLED && done_result[0] == (void *)50);
    reset();
}
static void test_settle(void) {   // the desktop stand-in's wait: every result there for the next delivery
    for (int i = 1; i <= 3; i++) phone_job(quick, (void *)(intptr_t)i, on_done);
    assert(jobs_settle(2) == 0 && jobs_deliver(PHONE_JOB_PER_PASS) == 3 && done_n == 3);
    reset();
    phone_job(gated, (void *)1, on_done); phone_job(quick, (void *)2, on_done);
    wait_entered(1);
    assert(jobs_settle(0.05) >= 1);   // the gated one still runs: it gives up after 50 ms
    open_gate();
    assert(jobs_settle(2) == 0 && jobs_deliver(PHONE_JOB_PER_PASS) == 2);
    reset();
}
static void test_chain(void) {   // done may start the next job, even when the table was full
    int ids[PHONE_JOBS_MAX];
    ids[0] = phone_job(gated, (void *)0, on_done_chain);
    wait_entered(1);
    for (int i = 1; i < PHONE_JOBS_MAX; i++) assert((ids[i] = phone_job(nop, (void *)(intptr_t)i, on_done)) > 0);
    open_gate();
    for (int i = 0; i < 2000 && chained == -100; i++) { jobs_deliver(1); sleep_ms(1); }
    assert(chained > 0);
    deliver_until(PHONE_JOBS_MAX + 1);
    assert(done_n == PHONE_JOBS_MAX + 1);
#if PHONE_JOB_WORKERS > 1   // (another worker can finish the chained job before the last queued one: it's delivered, somewhere)
    int seen = 0; for (int i = 0; i <= PHONE_JOBS_MAX; i++) seen += done_ids[i] == 63;
    assert(seen == 1);
#else                       // (one worker: queue order, so it's the last one)
    assert(done_ids[PHONE_JOBS_MAX] == 63);
#endif
    reset();
}
#if PHONE_JOB_WORKERS > 1
static void test_workers(void) {   // two workers: two gated jobs run at once
    phone_job(gated, (void *)1, on_done); phone_job(gated, (void *)2, on_done);
    wait_entered(2);
    open_gate(); deliver_until(2); assert(done_n == 2);
    reset();
}
#endif
static void test_stop(void) {   // a running job that stops when cancelled, two queued, one finished; then app_stop
    assert(phone_job(quick, (void *)4, on_done) > 0);
    assert(!jobs_settle(2));   // finished, not delivered before stop
    phone_job(gated, (void *)1, on_done);
    for (int w = 1; w < PHONE_JOB_WORKERS; w++) phone_job(gated, (void *)(intptr_t)(10 + w), on_done);
    wait_entered(PHONE_JOB_WORKERS);
    phone_job(quick, (void *)2, on_done); phone_job_for(3, quick, (void *)3, on_done);
    lifecycle_stop("test");
    assert(done_n == 3 + PHONE_JOB_WORKERS && done_on_main && cancelled_seen[1] && ran[2] == 0 && ran[3] == 0);
    for (int i = 0; i < done_n; i++) assert(done_status[i] == PHONE_JOB_CANCELLED);
    assert(phone_jobs_pending(-1) == 0);
    assert(phone_job(quick, (void *)4, on_done) == PHONE_JOB_STOPPED);
#ifndef NO_APP_STOP
    assert(stops == 1 && stop_saw_done == 3 + PHONE_JOB_WORKERS && stop_job == PHONE_JOB_STOPPED);   // after every done; no jobs in it
#endif
    lifecycle_stop("again");
#ifndef NO_APP_STOP
    assert(stops == 1);
#endif
}
static void test_stuck(void) {   // a job that ignores the cancel: the stop waits PHONE_JOB_STOP_WAIT_S, then goes on
    phone_job(stuck, (void *)1, on_done);
    wait_entered(1);
    phone_job(quick, (void *)2, on_done);
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    lifecycle_stop("test");
    clock_gettime(CLOCK_MONOTONIC, &b);
    double took = (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) / 1e9;
    assert(took >= PHONE_JOB_STOP_WAIT_S - 0.01 && took < PHONE_JOB_STOP_WAIT_S + 1);
    assert(done_n == 1 && done_ids[0] == 2 && done_status[0] == PHONE_JOB_CANCELLED);   // the queued one; not the stuck one
    assert(strstr(last_log, "1 job still running"));
#ifndef NO_APP_STOP
    assert(stops == 0);   // cleanup could free state still used by the worker
#endif
    open_gate();
}

int main(int argc, char **argv) {
    main_thread = pthread_self();
    if (argc > 1 && !strcmp(argv[1], "stuck")) { test_stuck(); printf("jobs (stuck): ok\n"); return 0; }
    test_basic(); test_bounded(); test_cancel(); test_settle(); test_chain();
#if PHONE_JOB_WORKERS > 1
    test_workers();
#endif
    test_stop();
    printf("jobs: ok\n");
    return 0;
}
