// One VM per invocation. No phone host, game interaction or background service.
#include <stdio.h>
#include <time.h>
#include "engine.h"

int main(void) {
    FILE *log = fopen("/data/fruitbasket/rntrial.log", "a");
    if (!log) return 2;
    fprintf(log, "%lld start\n", (long long)time(NULL));
    fflush(log);
    char summary[256] = {0};
    int rc = trial_run(summary, sizeof summary);
    fprintf(log, "%lld %s %s\n", (long long)time(NULL), rc ? "FAIL" : "PASS", summary);
    fclose(log);
    return rc;
}
