// jobs.h - background work for apps (phone_job, phone.h) and the app's stop (app_stop). Included by client.c, and by a
// desktop stand-in for phone.h: everything here needs only pthreads, phone_log and (for the stop) the app's app_stop.
//
// A fixed table of PHONE_JOBS_MAX jobs, one table for queued, running and finished-but-not-delivered ones, so the
// memory is bounded and a full table answers PHONE_JOB_BUSY at once. PHONE_JOB_WORKERS threads (1 unless the app
// builds with -DPHONE_JOB_WORKERS=n, at most 4), started on the first phone_job: apps that never call it get no
// thread. Each job's work runs on a worker; its done callback runs on the main loop (jobs_deliver, beside the text
// input's ti_tick), once per accepted job that returns before shutdown, with PHONE_JOB_CANCELLED after a cancel, so the app can
// always free what it handed over and what the work returned. Delivery follows finishing order, a few per loop pass.
//
// Stopping (jobs_stop, lifecycle_stop): no new jobs from then on, queued ones are cancelled without running, running
// ones see phone_job_cancelled() and get up to PHONE_JOB_STOP_WAIT_S to return; then every finished job is delivered
// (cancelled) and app_stop runs. A job still running after that is left behind (logged): skip app_stop and let the process exit with it.
#pragma once
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>
#include "phone.h"

#ifndef PHONE_JOB_WORKERS
#define PHONE_JOB_WORKERS 1
#endif
_Static_assert(PHONE_JOB_WORKERS >= 1 && PHONE_JOB_WORKERS <= 4, "PHONE_JOB_WORKERS: 1..4");
#ifndef PHONE_JOB_STOP_WAIT_S
#define PHONE_JOB_STOP_WAIT_S 2.0   // how long a stopping app waits for running jobs (they should check phone_job_cancelled)
#endif
#ifndef PHONE_JOB_PER_PASS
#define PHONE_JOB_PER_PASS 8        // done callbacks per main loop pass (the rest go out on the next passes)
#endif
#ifndef JOBS_LOG
#define JOBS_LOG phone_log
#endif

enum { JOB_FREE, JOB_QUEUED, JOB_RUNNING, JOB_FINISHED };
static struct job {
    phone_job_fn work; phone_job_done_fn done; void *arg, *result;
    int id, owner, state, cancelled; uint64_t order;   // order: queue order while queued, finishing order once finished
} jobs[PHONE_JOBS_MAX];
static pthread_mutex_t jobs_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t jobs_work = PTHREAD_COND_INITIALIZER, jobs_change = PTHREAD_COND_INITIALIZER;
static int jobs_last_id, jobs_stopping, jobs_threads, jobs_running;
static uint64_t jobs_order;
static __thread struct job *jobs_current;   // the job this worker runs (phone_job_cancelled)

static struct job *jobs_find(int id) {   // (locked) an accepted, not yet delivered job
    for (int i = 0; i < PHONE_JOBS_MAX; i++) if (jobs[i].state != JOB_FREE && jobs[i].id == id) return &jobs[i];
    return NULL;
}
static struct job *jobs_oldest(int state) {   // (locked)
    struct job *o = NULL;
    for (int i = 0; i < PHONE_JOBS_MAX; i++) if (jobs[i].state == state && (!o || jobs[i].order < o->order)) o = &jobs[i];
    return o;
}
static void jobs_finish(struct job *j, void *result) {   // (locked) -> waits for the main loop
    j->result = result; j->state = JOB_FINISHED; j->order = ++jobs_order;
    pthread_cond_broadcast(&jobs_change);
}
static void jobs_cancel_locked(struct job *j) {
    __atomic_store_n(&j->cancelled, 1, __ATOMIC_RELEASE);
    if (j->state == JOB_QUEUED) jobs_finish(j, NULL);   // never runs; its done still comes (to free arg)
}
static void *jobs_worker(void *unused) {
    (void)unused;
    pthread_mutex_lock(&jobs_lock);
    for (;;) {
        struct job *j;
        while (!(j = jobs_oldest(JOB_QUEUED)) && !jobs_stopping) pthread_cond_wait(&jobs_work, &jobs_lock);
        if (!j) break;   // stopping, and nothing queued (jobs_stop cancels what was)
        j->state = JOB_RUNNING; jobs_running++;
        phone_job_fn work = j->work; void *arg = j->arg;
        pthread_mutex_unlock(&jobs_lock);
        jobs_current = j; void *result = work(arg); jobs_current = NULL;
        pthread_mutex_lock(&jobs_lock);
        jobs_running--; jobs_finish(j, result);
    }
    jobs_threads--; pthread_cond_broadcast(&jobs_change);
    pthread_mutex_unlock(&jobs_lock);
    return NULL;
}

int phone_job_for(int owner, phone_job_fn work, void *arg, phone_job_done_fn done) {
    if (!work) return PHONE_JOB_BAD;
    pthread_mutex_lock(&jobs_lock);
    int r;
    struct job *j = NULL;
    for (int i = 0; i < PHONE_JOBS_MAX && !j; i++) if (jobs[i].state == JOB_FREE) j = &jobs[i];
    if (jobs_stopping) r = PHONE_JOB_STOPPED;
    else if (!j) r = PHONE_JOB_BUSY;
    else {
        r = 0;
        while (jobs_threads < PHONE_JOB_WORKERS) {   // (the first job starts them; a failure is retried on the next)
            pthread_t th;
#ifdef PHONE_JOB_STACK_BYTES
            pthread_attr_t attr;
            if (pthread_attr_init(&attr)) break;
            int err = pthread_attr_setstacksize(&attr, PHONE_JOB_STACK_BYTES);
            if (!err) err = pthread_create(&th, &attr, jobs_worker, NULL);
            pthread_attr_destroy(&attr);
            if (err) break;   // never silently run on a smaller stack
#else
            if (pthread_create(&th, NULL, jobs_worker, NULL)) break;
#endif
            pthread_detach(th); jobs_threads++;
        }
        if (!jobs_threads) { r = PHONE_JOB_FAILED; JOBS_LOG("jobs: no worker thread"); }
    }
    if (!r) {
        do jobs_last_id = jobs_last_id == INT_MAX ? 1 : jobs_last_id + 1; while (jobs_find(jobs_last_id));
        *j = (struct job){ .work = work, .done = done, .arg = arg, .id = jobs_last_id, .owner = owner,
                           .state = JOB_QUEUED, .order = ++jobs_order };
        r = j->id; pthread_cond_signal(&jobs_work);
    }
    pthread_mutex_unlock(&jobs_lock);
    return r;
}
int phone_job(phone_job_fn work, void *arg, phone_job_done_fn done) { return phone_job_for(0, work, arg, done); }
int phone_job_cancel(int id) {
    pthread_mutex_lock(&jobs_lock);
    struct job *j = id > 0 ? jobs_find(id) : NULL;
    if (j) jobs_cancel_locked(j);
    pthread_mutex_unlock(&jobs_lock);
    return j ? 0 : -1;
}
int phone_job_cancel_owner(int owner) {
    if (!owner) return 0;   // (owner 0: jobs nobody owns, never cancelled together)
    int n = 0;
    pthread_mutex_lock(&jobs_lock);
    for (int i = 0; i < PHONE_JOBS_MAX; i++)
        if (jobs[i].state != JOB_FREE && jobs[i].owner == owner && !jobs[i].cancelled) { jobs_cancel_locked(&jobs[i]); n++; }
    pthread_mutex_unlock(&jobs_lock);
    return n;
}
int phone_job_cancelled(void) {
    struct job *j = jobs_current;
    return j ? __atomic_load_n(&j->cancelled, __ATOMIC_ACQUIRE) : 0;
}
int phone_jobs_pending(int owner) {
    int n = 0;
    pthread_mutex_lock(&jobs_lock);
    for (int i = 0; i < PHONE_JOBS_MAX; i++) if (jobs[i].state != JOB_FREE && (owner < 0 || jobs[i].owner == owner)) n++;
    pthread_mutex_unlock(&jobs_lock);
    return n;
}

// main loop: up to max finished jobs' done callbacks (the slot is free again first: done may start the next job)
static int jobs_deliver(int max) {
    int n = 0;
    while (n < max) {
        pthread_mutex_lock(&jobs_lock);
        struct job *j = jobs_oldest(JOB_FINISHED), c;
        if (j) { c = *j; j->state = JOB_FREE; j->work = NULL; j->done = NULL; j->arg = j->result = NULL; pthread_cond_broadcast(&jobs_change); }
        pthread_mutex_unlock(&jobs_lock);
        if (!j) break;
        n++;
        if (c.done) c.done(c.result, c.cancelled ? PHONE_JOB_CANCELLED : PHONE_JOB_DONE, c.arg);
    }
    return n;
}
static void jobs_deadline(struct timespec *until, double wait_s) {
    clock_gettime(CLOCK_REALTIME, until);
    long long ns = until->tv_nsec + (long long)(wait_s > 0 ? wait_s * 1e9 : 0);
    until->tv_sec += ns / 1000000000; until->tv_nsec = ns % 1000000000;
}
// desktop tests: wait (up to wait_s) until no job is queued or running, so the next jobs_deliver sees every result
// (the client never waits: it delivers what has finished). Returns how many are still queued or running.
__attribute__((unused)) static int jobs_settle(double wait_s) {
    struct timespec until; jobs_deadline(&until, wait_s);
    pthread_mutex_lock(&jobs_lock);
    int left;
    for (;;) {
        left = 0;
        for (int i = 0; i < PHONE_JOBS_MAX; i++) left += jobs[i].state == JOB_QUEUED || jobs[i].state == JOB_RUNNING;
        if (!left || pthread_cond_timedwait(&jobs_change, &jobs_lock, &until) == ETIMEDOUT) break;
    }
    pthread_mutex_unlock(&jobs_lock);
    return left;
}
// leaving: refuse new jobs, cancel the rest, wait up to wait_s for running ones, deliver every finished one. Returns
// how many are still running (left behind).
static int jobs_stop(double wait_s) {
    pthread_mutex_lock(&jobs_lock);
    jobs_stopping = 1;
    for (int i = 0; i < PHONE_JOBS_MAX; i++) if (jobs[i].state != JOB_FREE) jobs_cancel_locked(&jobs[i]);
    pthread_cond_broadcast(&jobs_work);
    struct timespec until; jobs_deadline(&until, wait_s);
    while (jobs_running && pthread_cond_timedwait(&jobs_change, &jobs_lock, &until) != ETIMEDOUT) {}
    int stuck = jobs_running;
    pthread_mutex_unlock(&jobs_lock);
    while (jobs_deliver(PHONE_JOBS_MAX)) {}
    return stuck;
}

// the app is leaving (the stop trigger, or a newer run took over): jobs first, then the app's own cleanup, once
void app_stop(void) __attribute__((weak));
static void lifecycle_stop(const char *why) {
    static int done;
    if (done) return;
    done = 1;
    int stuck = jobs_stop(PHONE_JOB_STOP_WAIT_S);
    if (stuck) JOBS_LOG("stopping (%s): %d job%s still running, left behind", why, stuck, stuck == 1 ? "" : "s");
    else if (app_stop) app_stop();   // a stuck worker might still use state freed by app_stop
}
