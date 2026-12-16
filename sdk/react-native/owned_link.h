// owned_link.h - owned.h's provider on top of the SDK's whole-snapshot transfer (phone_owned.h, experimental, opt-in:
// RN_SETTLE=1 with FB_OWNED_PORTRAIT and screen(app, owned=True)).
//
// owned.h talks per square (put / alive / drop); the SDK moves one whole 512 x 1024 snapshot at a time and only says
// ready once the host's provider confirmed all eight tiles of it. The boundary between the two is owned.h's
// owned_on_frame callback (owned_link_attach): every frame owned_frame takes is sent whole from there (phone_owned_submit), and from then on
// - put(i) answers 1 only for a square of that very frame (owned.h's own copy, so the pointer says which frame) and
//   only while the SDK says that snapshot is ready: all eight squares turn 1 in the same tick, never some of them
// - alive(i) is the same readiness: a lost snapshot loses every square at once (owned.h clears the mask first)
// - a newer frame replaces the snapshot (the SDK starts a new generation; the old one's readiness ends at once)
// - when the last square put for the current frame is dropped (the phone closed, or the snapshot was lost), the
//   snapshot is cancelled; a put after a loss in the same session sends the same frame again, backing off
// Without a host that takes snapshots (no PH_CAP_OWNED, not registered) nothing is sent, put stays 0 and the 384 x
// 640 pictures stay up; owned_link_usable says so up front, so the client takes no snapshots at all.
//
// Diagnostics (the app's log, no content): "owned: ..." lines for a send, a refusal, the host not taking snapshots,
// and a snapshot that ended. client.c logs the actual switch (INT_OWNED_READY to and from 0xFF).
#pragma once
#include "owned.h"
#include <stddef.h>
#include <stdint.h>

// The whole-frame boundary: phone_owned.h's calls (owned_link_phone below), or a test's.
struct owned_link_ops {
    int (*supported)(void);                          // 1: the host can take snapshots
    int (*submit)(const void *tiles, size_t size);   // > 0: the snapshot's id; negative: not sent (PHONE_OWNED_E_*)
    int (*ready)(uint32_t id);                       // 1 only while every tile of that snapshot is confirmed
    void (*cancel)(void);                            // stop showing it (ready drops at once)
    // 1 while id is being sent, waited on or shown; 0 once it ended (why / code: PHONE_OWNED_WHY_* / _C_*)
    int (*going)(uint32_t id, int *why, int32_t *code);
};

#define OWNED_LINK_RETRY_S 0.5
#define OWNED_LINK_RETRY_MAX_S 8.0

struct owned_link {
    const struct owned_link_ops *ops;
    struct owned_provider provider;
    const unsigned char *frame;   // the frame last given (owned.h's copy); NULL: none
    uint32_t id;                  // the snapshot sent for it; 0: none going
    uint8_t cur;                  // squares put for the current frame and not dropped since
    int off;                      // logged: the host takes no snapshots
    int refused;                  // the last submit's error (logged once per kind)
    double retry_at, backoff;
    unsigned sends, ends;         // counters (tests, logs)
};

static inline int owned_link_usable(const struct owned_link *l) { return l->ops && l->ops->supported() == 1; }

static inline void owned_link_send(struct owned_link *l, double now) {
    if (!owned_link_usable(l)) {
        if (!l->off) phone_log("owned: the host takes no snapshots: 384 x 640 pictures only");
        l->off = 1;
        l->retry_at = now + l->backoff;
        return;
    }
    if (l->off) phone_log("owned: the host takes snapshots again");
    l->off = 0;
    int r = l->ops->submit(l->frame, OWNED_FRAME);
    if (r > 0) {
        l->id = (uint32_t)r;
        l->refused = 0;
        l->sends++;
        phone_log("owned: snapshot %u sent (512 x 1024, 8 squares)", l->id);
        return;
    }
    if (r != l->refused) phone_log("owned: snapshot not sent (%d): 384 x 640 pictures", r);
    l->refused = r;
    l->retry_at = now + l->backoff;
    l->backoff = l->backoff * 2 < OWNED_LINK_RETRY_MAX_S ? l->backoff * 2 : OWNED_LINK_RETRY_MAX_S;
}

// The snapshot ended by itself (the host lost or refused it, the SDK cancelled it): sent again later.
static inline void owned_link_ended(struct owned_link *l, double now) {
    int why = 0;
    int32_t code = 0;
    l->ops->going(l->id, &why, &code);
    phone_log("owned: snapshot %u ended (why %d, code %d): 384 x 640 pictures", l->id, why, (int)code);
    l->id = 0;
    l->ends++;
    l->retry_at = now + l->backoff;
    l->backoff = l->backoff * 2 < OWNED_LINK_RETRY_MAX_S ? l->backoff * 2 : OWNED_LINK_RETRY_MAX_S;
}

static inline void owned_link_frame(void *ctx, const unsigned char *native) {
    struct owned_link *l = (struct owned_link *)ctx;
    l->frame = native;
    l->cur = 0;   // (squares of an earlier frame still held are owned.h's to drop; they no longer count here)
    l->backoff = OWNED_LINK_RETRY_S;
    uint32_t was = l->id;
    l->id = 0;
    owned_link_send(l, phone_now());   // (a newer one replaces the older in the SDK)
    if (was && !l->id) l->ops->cancel();   // (not sent: the older one mustn't stay up)
}

static inline int owned_link_put(void *ctx, int i, const unsigned char *square) {
    struct owned_link *l = (struct owned_link *)ctx;
    if (!l->frame || square != l->frame + (size_t)i * OWNED_SQUARE) return 0;   // not the frame it was given
    double now = phone_now();
    if (l->id && !l->ops->going(l->id, NULL, NULL)) owned_link_ended(l, now);
    if (!l->id) {
        if (now >= l->retry_at) owned_link_send(l, now);
        if (!l->id) return 0;
    }
    l->cur |= (uint8_t)(1u << i);
    if (l->ops->ready(l->id) != 1) return 0;
    l->backoff = OWNED_LINK_RETRY_S;
    return 1;
}

static inline int owned_link_alive(void *ctx, int i) {
    struct owned_link *l = (struct owned_link *)ctx;
    (void)i;
    return l->frame && l->id && l->ops->ready(l->id) == 1;
}

static inline void owned_link_drop(void *ctx, int i) {
    struct owned_link *l = (struct owned_link *)ctx;
    uint8_t bit = (uint8_t)(1u << i);
    if (!(l->cur & bit)) return;
    l->cur &= (uint8_t)~bit;
    if (!l->cur && l->id) {   // nothing binds this snapshot any more
        l->ops->cancel();
        l->id = 0;
        // (still the same session after a loss: sent again from a later put, backing off; a new frame sends at once)
        double now = phone_now();
        l->retry_at = now + l->backoff;
        l->backoff = l->backoff * 2 < OWNED_LINK_RETRY_MAX_S ? l->backoff * 2 : OWNED_LINK_RETRY_MAX_S;
    }
}

static inline const struct owned_provider *owned_link_init(struct owned_link *l, const struct owned_link_ops *ops) {
    memset(l, 0, sizeof *l);
    l->ops = ops;
    l->backoff = OWNED_LINK_RETRY_S;
    l->provider.put = owned_link_put;
    l->provider.alive = owned_link_alive;
    l->provider.drop = owned_link_drop;
    l->provider.ctx = l;
    return &l->provider;
}
// After owned_init with owned_link_init's provider: the whole-frame boundary. Without it put never answers 1.
static inline void owned_link_attach(struct owned_link *l, struct owned *o) { owned_on_frame(o, owned_link_frame, l); }

#ifdef FB_OWNED_PORTRAIT
#include "phone_owned.h"
_Static_assert(PHONE_OWNED_BYTES == OWNED_FRAME && PHONE_OWNED_TILE_BYTES == OWNED_SQUARE &&
               PHONE_OWNED_TILES == OWNED_N, "phone_owned.h / owned.h");
static inline int owned_link_phone_going(uint32_t id, int *why, int32_t *code) {
    struct phone_owned_status st;
    phone_owned_status(&st);
    if (why) *why = st.why;
    if (code) *code = st.code;
    return st.snapshot == id &&
           (st.state == PHONE_OWNED_SENDING || st.state == PHONE_OWNED_WAITING || st.state == PHONE_OWNED_READY);
}
static const struct owned_link_ops owned_link_phone = {phone_owned_supported, phone_owned_submit, phone_owned_ready,
                                                       phone_owned_cancel, owned_link_phone_going};
#endif
