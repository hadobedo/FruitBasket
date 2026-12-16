// owned_surface_host.h - phoned's end of owned_surface.h: takes snapshots from apps and hands them to a provider.
// Not wired into host.c yet. To wire it: one static struct ows_host, ows_host_init with the real provider (none on
// the console yet: leave it out and ows_host_caps() stays 0, so no app ever sends), ows_host_receive from net_poll
// before the registration lookup (PH_OWN_* types), ows_host_tick once per loop, ows_host_caps() | into reply()'s caps,
// ows_host_app_gone from app_drop. Single-threaded, like the rest of phoned; never blocks.
//
// The provider is the boundary to whatever makes the snapshot show (on the console: the game's texture
// dictionaries). It is given the stage's buffer, which stays untouched until release.
#pragma once
#include <string.h>
#include <netinet/in.h>
#include "owned_surface.h"

#ifndef OWS_HOST_STAGES
#define OWS_HOST_STAGES 2     // snapshots held at once (one per app): OWS_BYTES each
#endif
#ifndef OWS_HOST_RETRY_S
#define OWS_HOST_RETRY_S 0.1  // a busy provider is asked again this often
#endif
#define OWS_HOST_HASH_TRIES 3 // a tile whose bytes don't match its hash this often fails the snapshot

enum { OWS_P_OK = 0, OWS_P_BUSY = 1 };   // submit's answers (negative: refused)
struct ows_provider {
    // The complete snapshot (OWS_BYTES at tiles, valid until release). OWS_P_OK: taken, confirmation comes through
    // poll. OWS_P_BUSY: not now (asked again). Negative: refused (the snapshot fails).
    int (*submit)(void *ctx, int stage, const char *slug, uint32_t gen, const uint8_t *tiles);
    // The tiles (bit i = tile i) it holds exactly as submitted and shows under their names now; negative: lost.
    // Asked every tick from submit on, READY included (a lost snapshot is reported).
    int (*poll)(void *ctx, int stage, uint32_t gen);
    // Stop using the snapshot: cancelled, replaced, its app gone, or lost. Called once per OWS_P_OK submit.
    void (*release)(void *ctx, int stage, uint32_t gen);
    void *ctx;
};
// 1 while slug is registered with this token (host.c: app_find(slug) && ->token == token).
typedef int (*ows_app_fn)(void *ctx, const char *slug, uint32_t token);
typedef void (*ows_reply_fn)(void *ctx, const struct sockaddr_in *to, const void *msg, size_t n);

struct ows_stage {
    int used, state, taken, hash_bad;   // taken: the provider has it (release owed)
    int32_t code;
    char slug[24]; uint32_t token, gen;
    uint32_t have[OWS_CHUNKS / 32], hash[OWS_TILES];
    uint8_t ready;
    double heard, retry;
    struct sockaddr_in addr;
    uint8_t buf[OWS_BYTES];
};
struct ows_host {
    const struct ows_provider *provider;   // NULL: off (no caps bit, every BEGIN answered FAILED)
    ows_app_fn app_ok; ows_reply_fn reply; void *ctx;
    uint32_t seq;
    struct ows_stage st[OWS_HOST_STAGES];
};

static inline void ows_host_init(struct ows_host *h, const struct ows_provider *p, ows_app_fn app_ok,
                                 ows_reply_fn reply, void *ctx) {
    memset(h, 0, sizeof *h);
    h->provider = p; h->app_ok = app_ok; h->reply = reply; h->ctx = ctx;
}
static inline uint32_t ows_host_caps(const struct ows_host *h) { return h->provider ? PH_CAP_OWNED : 0; }

static inline void ows_host_send(struct ows_host *h, const struct sockaddr_in *to, const char *slug, uint32_t token,
                                 uint32_t gen, int state, int32_t code, const struct ows_stage *s) {
    struct ph_own_status m; memset(&m, 0, sizeof m);
    ows_hdr(&m.h, PH_OWN_STATUS, sizeof m, slug, token);
    m.gen = gen; m.seq = ++h->seq; m.state = (uint8_t)state; m.code = code;
    if (s) { memcpy(m.have, s->have, sizeof m.have); m.ready = s->ready; }
    h->reply(h->ctx, to, &m, sizeof m);
}
static inline void ows_stage_status(struct ows_host *h, struct ows_stage *s) {
    ows_host_send(h, &s->addr, s->slug, s->token, s->gen, s->state, s->code, s);
}
static inline void ows_stage_free(struct ows_host *h, struct ows_stage *s) {
    if (s->taken && h->provider && h->provider->release) h->provider->release(h->provider->ctx, (int)(s - h->st), s->gen);
    s->used = s->taken = 0;
}
static inline struct ows_stage *ows_stage_of(struct ows_host *h, const char *slug) {
    for (int i = 0; i < OWS_HOST_STAGES; i++)
        if (h->st[i].used && !strncmp(h->st[i].slug, slug, sizeof h->st[i].slug)) return &h->st[i];
    return NULL;
}
static inline void ows_host_app_gone(struct ows_host *h, const char *slug) {
    struct ows_stage *s = ows_stage_of(h, slug);
    if (s) ows_stage_free(h, s);
}
static inline int ows_stage_complete(const struct ows_stage *s) {
    for (int i = 0; i < OWS_CHUNKS / 32; i++) if (s->have[i] != 0xFFFFFFFFu) return 0;
    return 1;
}
static inline void ows_stage_fail(struct ows_host *h, struct ows_stage *s, int32_t code) {
    if (s->taken && h->provider->release) h->provider->release(h->provider->ctx, (int)(s - h->st), s->gen);
    s->taken = 0; s->ready = 0;
    s->state = OWS_S_FAILED; s->code = code;   // (kept until a newer gen, a cancel or the idle timeout: the app learns it)
    ows_stage_status(h, s);
}
static inline void ows_stage_submit(struct ows_host *h, struct ows_stage *s, double now) {
    int r = h->provider->submit(h->provider->ctx, (int)(s - h->st), s->slug, s->gen, s->buf);
    if (r == OWS_P_OK) { s->taken = 1; s->state = OWS_S_PROVIDING; s->code = 0; }
    else if (r == OWS_P_BUSY) { s->state = OWS_S_BUSY; s->code = 0; s->retry = now + OWS_HOST_RETRY_S; }
    else { ows_stage_fail(h, s, OWS_C_REFUSED); return; }
    ows_stage_status(h, s);
}

// A datagram from an app: 1 if it was one of these (handled), 0 if not.
static inline int ows_host_receive(struct ows_host *h, const void *msg, size_t n, const struct sockaddr_in *from,
                                   double now) {
    const struct ph_hdr *hd = msg;
    if (n < sizeof *hd || hd->ver != PH_VER) return 0;
    if (hd->type != PH_OWN_BEGIN && hd->type != PH_OWN_CHUNK && hd->type != PH_OWN_CANCEL) return 0;
    char slug[24]; memcpy(slug, hd->slug, sizeof slug); slug[sizeof slug - 1] = 0;
    uint32_t token = hd->token;
    if (hd->type == PH_OWN_CHUNK) {
        const struct ph_own_chunk *c = msg;
        if (n < offsetof(struct ph_own_chunk, data) + OWS_CHUNK || c->n != OWS_CHUNK) return 1;
        if (c->tile >= OWS_TILES || c->idx >= OWS_TILE_CHUNKS) return 1;
        struct ows_stage *s = ows_stage_of(h, slug);
        if (!s || s->token != token || s->gen != c->gen || s->state != OWS_S_RECEIVING) return 1;   // (late, stale, or done)
        s->heard = now; s->addr = *from;
        int k = c->tile * OWS_TILE_CHUNKS + c->idx;
        if (s->have[k / 32] >> (k % 32) & 1) return 1;   // (a duplicate)
        memcpy(s->buf + (size_t)c->tile * OWS_TILE_BYTES + (size_t)c->idx * OWS_CHUNK, c->data, OWS_CHUNK);
        s->have[k / 32] |= 1u << (k % 32);
        uint32_t tbits = 0xFFFFu << (c->tile % 2 * 16);   // this tile's 16 bits
        if ((s->have[c->tile / 2] & tbits) == tbits &&
            ows_hash(s->buf + (size_t)c->tile * OWS_TILE_BYTES, OWS_TILE_BYTES) != s->hash[c->tile]) {
            s->have[c->tile / 2] &= ~tbits;   // sent again from the top
            if (++s->hash_bad >= OWS_HOST_HASH_TRIES) ows_stage_fail(h, s, OWS_C_HASH);
            else ows_stage_status(h, s);
            return 1;
        }
        if (ows_stage_complete(s)) ows_stage_submit(h, s, now);
        return 1;
    }
    if (!h->app_ok || !h->app_ok(h->ctx, slug, token)) {
        ows_host_send(h, from, slug, token, hd->type == PH_OWN_BEGIN ? ((const struct ph_own_begin *)msg)->gen : 0,
                      hd->type == PH_OWN_CANCEL ? OWS_S_CANCELLED : OWS_S_NOAPP, 0, NULL);
        return 1;
    }
    struct ows_stage *s = ows_stage_of(h, slug);
    if (hd->type == PH_OWN_CANCEL) {
        if (n < sizeof(struct ph_own_cancel)) return 1;
        uint32_t gen = ((const struct ph_own_cancel *)msg)->gen;
        if (s && s->token == token && !ows_newer(s->gen, gen)) ows_stage_free(h, s);   // (that gen or older: it goes)
        ows_host_send(h, from, slug, token, gen, OWS_S_CANCELLED, 0, NULL);
        return 1;
    }
    const struct ph_own_begin *b = msg;
    if (n < sizeof *b) return 1;
    if (!h->provider) { ows_host_send(h, from, slug, token, b->gen, OWS_S_FAILED, OWS_C_REFUSED, NULL); return 1; }
    if (b->tiles != OWS_TILES || b->fmt != OWS_FMT_BC7 || b->tile_w != OWS_TILE_W || b->tile_h != OWS_TILE_H ||
        b->chunk != OWS_CHUNK || b->tile_bytes != OWS_TILE_BYTES || !b->gen) {
        ows_host_send(h, from, slug, token, b->gen, OWS_S_FAILED, OWS_C_BAD, NULL);
        return 1;
    }
    if (s && s->token == token) {
        if (s->gen == b->gen) { s->heard = now; s->addr = *from; ows_stage_status(h, s); return 1; }   // (poll / keepalive)
        if (!ows_newer(b->gen, s->gen)) { ows_host_send(h, from, slug, token, b->gen, OWS_S_STALE, 0, NULL); return 1; }
    }
    if (s) ows_stage_free(h, s);   // (replaced: a newer gen, or the app's new run)
    else for (int i = 0; i < OWS_HOST_STAGES && !s; i++) if (!h->st[i].used) s = &h->st[i];
    if (!s) { ows_host_send(h, from, slug, token, b->gen, OWS_S_BUSY, OWS_C_NOSTAGE, NULL); return 1; }
    s->used = 1; s->taken = 0; s->hash_bad = 0; s->ready = 0; s->code = 0;
    memcpy(s->slug, slug, sizeof s->slug); s->token = token; s->gen = b->gen;
    memset(s->have, 0, sizeof s->have); memcpy(s->hash, b->hash, sizeof s->hash);
    s->state = OWS_S_RECEIVING; s->heard = now; s->addr = *from;
    ows_stage_status(h, s);
    return 1;
}

// Once per loop: provider confirmations and losses, busy retries, apps gone or silent.
static inline void ows_host_tick(struct ows_host *h, double now) {
    const struct ows_provider *p = h->provider;
    for (int i = 0; i < OWS_HOST_STAGES; i++) {
        struct ows_stage *s = &h->st[i];
        if (!s->used) continue;
        if (!h->app_ok || !h->app_ok(h->ctx, s->slug, s->token) || now - s->heard > OWS_HOST_IDLE_S) {
            ows_stage_free(h, s);   // (its app is gone, re-registered or silent: nothing to tell it)
            continue;
        }
        if (s->state == OWS_S_BUSY && now >= s->retry) ows_stage_submit(h, s, now);
        else if ((s->state == OWS_S_PROVIDING || s->state == OWS_S_READY) && p->poll) {
            int r = p->poll(p->ctx, i, s->gen);
            if (r < 0) { ows_stage_fail(h, s, OWS_C_LOST); continue; }
            uint8_t ready = (uint8_t)(r & OWS_ALL);
            int state = ready == OWS_ALL ? OWS_S_READY : OWS_S_PROVIDING;
            if (ready != s->ready || state != s->state) { s->ready = ready; s->state = state; ows_stage_status(h, s); }
        }
    }
}
