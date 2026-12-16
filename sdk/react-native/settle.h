// settle.h - when to show a static 512 x 1024 snapshot in the owned squares (experimental, opt-in: RN_SETTLE=1).
//
// The 384 x 640 pictures stay the live view. Only after the screen has been quiet for a while (1 s at first) does the
// client encode the retained paint as eight squares (rn_snapshot_square, on the render worker) and hand them to
// owned.h, which puts them through the app's owned_provider and sets INT_OWNED_READY once all eight are in.
//
// LIVE     owned_tick(o, 0) every tick: mask 0, the last snapshot's names and dictionaries released by owned.h.
// SNAP     quiet long enough: one snapshot job is queued or running.
// OPEN     the job finished with the current gen: this tick opens owned.h's session and gives it the frame.
// PUBLISH  owned_tick(o, 1): squares go to the provider; nothing shows until all eight are in (mask 0xFF).
// STATIC   mask 0xFF.
// Any input (settle_input) or changed frame (settle_change) goes back to LIVE before that tick's owned_tick, so the
// mask clears in the same tick (a tick's ints go out before its pictures). The fallback already holds the settled
// frame, so going back costs sharpness, not content.
// Stale snapshots: every input, change or close bumps gen. The job checks it between squares and stops; a result that
// comes back with an older gen (or cancelled) is dropped. owned_frame also refuses a frame from before a close.
// Churn: no owned work while LIVE. A change that cuts a publish or a short static period short doubles the quiet time
// (up to quiet_max); a static period that outlasts the quiet time halves it again.
// No provider (NULL): every call returns at once. No snapshot jobs, no owned.h ticks, nothing sent.
#pragma once
#include "owned.h"
#include <stdatomic.h>

enum { SETTLE_LIVE, SETTLE_SNAP, SETTLE_OPEN, SETTLE_PUBLISH, SETTLE_STATIC };

struct settle {
    struct owned *o;
    double quiet_base, quiet_max, quiet;
    double last_activity, static_since;
    _Atomic unsigned gen;          // read by the snapshot job between squares
    unsigned snap_gen;
    const unsigned char *native;   // the finished snapshot, handed to owned.h in the next settle_tick
    int state, snap_job;
};

static inline int settle_on(const struct settle *s) { return s->o && s->o->provider; }

// o: owned_init'ed with the provider (NULL: settle stays off) and no hd callback (the client keeps drawing the live
// pictures itself).
static inline void settle_init(struct settle *s, struct owned *o, double quiet_base, double quiet_max) {
    memset(s, 0, sizeof *s);
    s->o = o;
    s->quiet = s->quiet_base = quiet_base;
    s->quiet_max = quiet_max;
    s->snap_job = -1;
}

// backoff: a content change (not input or a close), which backs off when it cut a publish or a short static period short
static inline void settle_revert(struct settle *s, double now, int backoff) {
    if (!settle_on(s)) return;
    atomic_fetch_add(&s->gen, 1);
    s->last_activity = now;
    if (s->snap_job > 0) phone_job_cancel(s->snap_job);   // a queued job never runs; a running one sees the new gen
    if (backoff && (s->state == SETTLE_PUBLISH || (s->state == SETTLE_STATIC && now - s->static_since < s->quiet)))
        s->quiet = s->quiet * 2 <= s->quiet_max ? s->quiet * 2 : s->quiet_max;
    s->state = SETTLE_LIVE;
}
static inline void settle_input(struct settle *s, double now) { settle_revert(s, now, 0); }
static inline void settle_change(struct settle *s, double now) { settle_revert(s, now, 1); }
// 1 while a snapshot job is queued or running: the client holds back its idle re-render meanwhile, so that render
// doesn't wait behind the job (and stop the client from reading the input that should cancel it)
static inline int settle_busy(const struct settle *s) { return s->snap_job > 0; }

// Once per app_tick, after the app's own work. visible: the live pictures show. ready: nothing else would paint soon
// (no render queued or running, no keyboard, no failure). 1: start a snapshot job now with gen s->snap_gen, then call
// settle_started with its id.
static inline int settle_tick(struct settle *s, double now, int visible, int ready) {
    if (!settle_on(s)) return 0;
    if (!visible && s->state != SETTLE_LIVE) settle_revert(s, now, 0);   // (a close isn't churn: no backoff)
    if (s->state == SETTLE_OPEN) {
        // one owned_tick per app tick: this one opens owned.h's session, the frame's squares go out from the next
        owned_tick(s->o, 1);
        s->state = owned_frame(s->o, owned_session(s->o), s->native, NULL) ? SETTLE_LIVE : SETTLE_PUBLISH;
        return 0;
    }
    int show = visible && (s->state == SETTLE_PUBLISH || s->state == SETTLE_STATIC);
    owned_tick(s->o, show);
    if (!show) {
        if (s->state != SETTLE_LIVE || !visible || !ready || s->snap_job > 0 || now - s->last_activity < s->quiet)
            return 0;
        s->state = SETTLE_SNAP;
        s->snap_gen = atomic_load(&s->gen);
        return 1;
    }
    if (s->state == SETTLE_PUBLISH && s->o->mask == OWNED_ALL) {
        s->state = SETTLE_STATIC;
        s->static_since = now;
    }
    if (s->state == SETTLE_STATIC && now - s->static_since >= s->quiet && s->quiet > s->quiet_base) {
        s->quiet = s->quiet / 2 >= s->quiet_base ? s->quiet / 2 : s->quiet_base;   // calm again: settle faster
        s->static_since = now;
    }
    return 0;
}
static inline void settle_started(struct settle *s, int job) {
    if (job > 0) s->snap_job = job;
    else s->state = SETTLE_LIVE;   // job table full: try again after the next quiet period
}
// The snapshot job calls this between squares (worker thread).
static inline int settle_stale(struct settle *s, unsigned gen) { return atomic_load(&s->gen) != gen; }

// The snapshot job's done callback (main loop), cancelled or not. gen: the one it started with; complete: all eight
// squares encoded. native stays untouched until the next snapshot job, which can't start before settle_tick used it.
static inline void settle_done(struct settle *s, unsigned gen, int complete, const unsigned char *native) {
    s->snap_job = -1;
    if (s->state != SETTLE_SNAP) return;
    if (!complete || gen != s->snap_gen || settle_stale(s, gen)) {
        s->state = SETTLE_LIVE;
        return;
    }
    s->native = native;
    s->state = SETTLE_OPEN;
}
