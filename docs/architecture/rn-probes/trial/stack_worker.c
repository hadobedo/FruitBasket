// Single isolated VM. The engine never runs if the requested stack is unavailable.
#include <pthread.h>
#ifdef __PROSPERO__
#include <pthread_np.h>
#endif
#include <stdio.h>
#include "engine.h"

enum { STACK_BYTES = 2 * 1024 * 1024 };
static int result = 1;
static void *run(void *arg) {
    FILE *log = arg;
    pthread_attr_t attr;
    size_t size = 0;
#ifdef __PROSPERO__
    if (pthread_attr_init(&attr)) return NULL;
    int rc = pthread_attr_get_np(pthread_self(), &attr);
#else
    int rc = pthread_getattr_np(pthread_self(), &attr);
    if (rc) return NULL;
#endif
    if (!rc) rc = pthread_attr_getstacksize(&attr, &size);
    pthread_attr_destroy(&attr);
    fprintf(log, "worker stack %zu, rc %d\n", size, rc);
    fflush(log);
    if (rc || size < STACK_BYTES) return NULL;
    char summary[TRIAL_SUMMARY_MAX + 1];
    result = trial_run(summary, sizeof summary);
    fprintf(log, "worker %s %s\n", result ? "FAIL" : "PASS", summary);
    return NULL;
}
int main(void) {
#ifdef __PROSPERO__
    FILE *log = fopen("/data/fruitbasket/rntrial.log", "a");
#else
    FILE *log = stdout;
#endif
    if (!log) return 2;
    pthread_attr_t attr;
    pthread_t thread;
    if (pthread_attr_init(&attr)) return 3;
    int rc = pthread_attr_setstacksize(&attr, STACK_BYTES);
    if (!rc) rc = pthread_create(&thread, &attr, run, log);
    pthread_attr_destroy(&attr);
    if (!rc) rc = pthread_join(thread, NULL);
    fprintf(log, "worker join rc=%d result=%d\n", rc, result);
    fclose(log);
    return rc || result;
}
