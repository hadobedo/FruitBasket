// Report the platform's actual default worker stack. No engine or game access.
#include <pthread.h>
#include <pthread_np.h>
#include <stdio.h>
static void *measure(void *arg) {
    pthread_attr_t attr;
    size_t size = 0;
    if (pthread_attr_init(&attr)) return NULL;
    int rc = pthread_attr_get_np(pthread_self(), &attr);
    if (!rc) rc = pthread_attr_getstacksize(&attr, &size);
    pthread_attr_destroy(&attr);
    if (!rc) *(size_t *)arg = size;
    return NULL;
}
int main(void) {
    size_t size = 0;
    pthread_t worker;
    if (pthread_create(&worker, NULL, measure, &size) || pthread_join(worker, NULL)) return 1;
    FILE *log = fopen("/data/fruitbasket/rntrial.log", "a");
    if (!log) return 2;
    fprintf(log, "default worker stack bytes = %zu\n", size);
    fclose(log);
    return !size;
}
