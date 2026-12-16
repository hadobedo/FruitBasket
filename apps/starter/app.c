#include <stdio.h>
#include "phone.h"
#include "app_gen.h"

static int limit, counting;

// Only one count can be in flight. The main loop sets the limit before
// starting the worker and reads the result after the worker is done.
static struct {
    int limit;
    int count;
} job;

static void show_limit(void) {
    phone_text(TXT_LIMIT, limit == 100 ? "100" : "1000");
}

static void *count_primes(void *arg) {
    int count = 0;
    for (int n = 2; n <= job.limit; n++) {
        int divisor = 2;
        while (divisor * divisor <= n && n % divisor) divisor++;
        if (divisor * divisor > n) count++;
    }
    job.count = count;
    return NULL;
}

static void show_count(void *result, int status, void *arg) {
    counting = 0;
    if (status != PHONE_JOB_DONE) {
        phone_text(TXT_RESULT, "Count cancelled");
        return;
    }

    char text[32];
    snprintf(text, sizeof text, "%d up to %d", job.count, job.limit);
    phone_text(TXT_RESULT, text);
}

void app_init(void) {
    limit = phone_pref_int("limit", 100) == 1000 ? 1000 : 100;
    show_limit();
    phone_text(TXT_RESULT, "Ready");
    phone_text(TXT_SETTINGS_STATUS, "-");
}

void app_tick(double now) {}

void app_event(int ev) {
    switch (ev) {
    case EV_STARTER_SETTINGS:
        phone_page(1);
        break;
    case EV_STARTER_BACK:
        phone_page(0);
        break;
    case EV_STARTER_LIMIT:
        limit = limit == 100 ? 1000 : 100;
        show_limit();
        if (phone_pref_set_int("limit", limit) || phone_pref_save())
            phone_text(TXT_SETTINGS_STATUS, "Could not save");
        else
            phone_text(TXT_SETTINGS_STATUS, "Saved");
        break;
    case EV_STARTER_COUNT:
        if (counting) break;
        job.limit = limit;
        counting = phone_job(count_primes, NULL, show_count) > 0;
        phone_text(TXT_RESULT, counting ? "Counting..." : "Could not start");
        break;
    }
}
