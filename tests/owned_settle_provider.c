// A TIMING MODEL of the missing console piece behind owned.h's owned_provider, for tests/owned_settle_test.py. Not a
// real provider: no such host path exists yet. Numbers from the earlier surfaces proof (owntex.c against a simulated
// gallery): one gallery call at a time, a submit is in 0.2 s after it starts, a retire frees its entry 0.2 s later,
// a dictionary can't take new pixels in place (retire, then submit), a retire waits for a running submit, and
// `icons_pending` of the free entries stay reserved for home icons.
#include <string.h>
#include "owned.h"

#define PM_OP_S 0.2
enum { PM_NONE, PM_SUBMIT, PM_RETIRE };
static struct {
    struct { int exists, retiring, want_drop; unsigned char bytes[OWNED_SQUARE]; } d[OWNED_N];
    int busy_op, busy_k, nq, queue_op[32], queue_k[32];
    double busy_until;
    int free_entries, icons_pending;
    unsigned puts, submits, retires, drops;
    unsigned char staged[OWNED_N][OWNED_SQUARE];   // what a queued submit will write
} pm;

static int pm_queued(int k, int op) {
    for (int i = 0; i < pm.nq; i++) if (pm.queue_k[i] == k && pm.queue_op[i] == op) return 1;
    return pm.busy_op == op && pm.busy_k == k;
}
static void pm_push(int op, int k) { pm.queue_op[pm.nq] = op; pm.queue_k[pm.nq] = k; pm.nq++; }
static void pm_pop(int i) {
    memmove(pm.queue_op + i, pm.queue_op + i + 1, (pm.nq - i - 1) * sizeof(int));
    memmove(pm.queue_k + i, pm.queue_k + i + 1, (pm.nq - i - 1) * sizeof(int));
    pm.nq--;
}
static void pm_run(double now) {   // advance the single gallery channel to now
    double start = now;
    for (;;) {
        if (pm.busy_op) {
            start = pm.busy_until;
            if (now < pm.busy_until) return;
            int k = pm.busy_k;
            if (pm.busy_op == PM_SUBMIT) { pm.d[k].exists = 1; memcpy(pm.d[k].bytes, pm.staged[k], OWNED_SQUARE); pm.submits++; }
            else { pm.d[k].exists = pm.d[k].retiring = 0; pm.retires++; pm.free_entries++; }
            pm.busy_op = PM_NONE;
            if (pm.d[k].want_drop && pm.d[k].exists) { pm.d[k].want_drop = 0; pm.d[k].retiring = 1; pm_push(PM_RETIRE, k); }
        }
        if (!pm.nq) return;
        int op = pm.queue_op[0], k = pm.queue_k[0];
        if (op == PM_SUBMIT && pm.free_entries - pm.icons_pending < 1) return;   // home icons first
        pm_pop(0);
        if (op == PM_SUBMIT) pm.free_entries--;
        pm.busy_op = op;
        pm.busy_k = k;
        pm.busy_until = start + PM_OP_S;
        start = now;
    }
}
static int pm_put(void *ctx, int k, const unsigned char *square) {
    (void)ctx;
    pm.puts++;
    pm_run(phone_now());
    pm.d[k].want_drop = 0;
    if (pm.d[k].exists && !pm.d[k].retiring && !memcmp(pm.d[k].bytes, square, OWNED_SQUARE)) return 1;
    memcpy(pm.staged[k], square, OWNED_SQUARE);   // a queued submit takes the newest bytes
    if (pm_queued(k, PM_SUBMIT)) return 0;
    if (pm.d[k].exists && !pm.d[k].retiring) { pm.d[k].retiring = 1; pm_push(PM_RETIRE, k); }
    pm_push(PM_SUBMIT, k);
    pm_run(phone_now());
    return 0;
}
static int pm_alive(void *ctx, int k) {
    (void)ctx;
    pm_run(phone_now());
    return pm.d[k].exists && !pm.d[k].retiring;
}
static void pm_drop(void *ctx, int k) {   // cancel what's queued, retire what's in (or will be)
    (void)ctx;
    pm.drops++;
    for (int i = 0; i < pm.nq; i++) if (pm.queue_k[i] == k && pm.queue_op[i] == PM_SUBMIT) pm_pop(i--);
    if (pm.busy_op == PM_SUBMIT && pm.busy_k == k) pm.d[k].want_drop = 1;
    else if (pm.d[k].exists && !pm.d[k].retiring) { pm.d[k].retiring = 1; pm_push(PM_RETIRE, k); }
    pm_run(phone_now());
}
static const struct owned_provider model = {pm_put, pm_alive, pm_drop, 0};
const struct owned_provider *owned_settle_model(void) { return &model; }

// for the driver
struct pm_view { unsigned puts, submits, retires, drops; int free_entries, idle, alive[OWNED_N]; const unsigned char *bytes[OWNED_N]; };
void pm_get(struct pm_view *v) {
    pm_run(phone_now());
    v->puts = pm.puts; v->submits = pm.submits; v->retires = pm.retires; v->drops = pm.drops;
    v->free_entries = pm.free_entries;
    v->idle = !pm.busy_op && !pm.nq;
    for (int k = 0; k < OWNED_N; k++) { v->alive[k] = pm.d[k].exists && !pm.d[k].retiring; v->bytes[k] = pm.d[k].bytes; }
}
void pm_set(int free_entries, int icons_pending) {
    pm.free_entries = free_entries;
    pm.icons_pending = icons_pending;
    pm_run(phone_now());
}
