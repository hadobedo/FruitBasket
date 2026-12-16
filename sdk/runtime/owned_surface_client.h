// owned_surface_client.h - the app's end of owned_surface.h: sends one static snapshot at a time and says when the
// host's provider confirmed it. Not wired into client.c yet. To wire it: ows_client_identity after every ack (the
// registration's slug and token, phone_host_caps()), ows_client_receive for PH_OWN_STATUS datagrams in rx(),
// ows_client_tick once per loop, and a send function on the app's socket (non-blocking: an EAGAIN is retried next tick).
// Without PH_CAP_OWNED in the host's caps nothing is sent: ows_client_begin answers OWS_E_OLDHOST.
//
// Holds its own copy of the snapshot (OWS_BYTES), so the app can render the next one meanwhile. Never blocks.
#pragma once
#include <string.h>
#include "owned_surface.h"

#ifndef OWS_BURST
#define OWS_BURST 16          // chunks per tick at most (64 KiB)
#endif
#ifndef OWS_POLL_S
#define OWS_POLL_S 0.05       // BEGIN again (status poll) this often while waiting; CANCEL again while cancelling
#endif
#ifndef OWS_KEEP_S
#define OWS_KEEP_S 1.0        // BEGIN again this often while READY (keeps the host's stage, learns a loss)
#endif
#ifndef OWS_SILENT_S
#define OWS_SILENT_S 3.0      // no STATUS for this long: OWS_FAILED, OWS_C_NOHOST
#endif
#define OWS_CANCEL_TRIES 20   // CANCELs before giving up on an answer (the host's idle timeout drops it then)

enum ows_client_state { OWS_IDLE = 0, OWS_SENDING, OWS_WAITING, OWS_READY, OWS_FAILED, OWS_CANCELLING };
enum { OWS_E_OLDHOST = -1, OWS_E_NOAPP = -2, OWS_E_ARG = -3 };

// 0 sent; negative: not sent (try again later). msg is a whole datagram for the host.
typedef int (*ows_send_fn)(void *ctx, const void *msg, size_t len);

struct ows_client {
    ows_send_fn send; void *ctx;
    char slug[24]; uint32_t token, caps; int registered;
    int state, host_state, cancel_tries, acked;   // acked: the host has a stage for gen (chunks may go)
    int32_t code;
    uint32_t gen, cancel_gen, seq;
    uint32_t have[OWS_CHUNKS / 32], pending[OWS_CHUNKS / 32], hash[OWS_TILES];
    uint8_t ready;
    double last_poll, heard;
    uint8_t tiles[OWS_BYTES];
    union { struct ph_own_chunk c; struct ph_own_begin b; struct ph_own_cancel x; } out;
};

static inline void ows_client_init(struct ows_client *c, ows_send_fn send, void *ctx) {
    memset(c, 0, sizeof *c);
    c->send = send; c->ctx = ctx;
}
static inline int ows_client_supported(const struct ows_client *c) {
    return c->registered && (c->caps & PH_CAP_OWNED);
}
static inline int ows_client_state(const struct ows_client *c) { return c->state; }
static inline uint32_t ows_client_gen(const struct ows_client *c) { return c->gen; }
// 1 only while the host's provider has confirmed every tile of the current snapshot for this registration.
static inline int ows_client_ready(const struct ows_client *c) { return c->state == OWS_READY && c->ready == OWS_ALL; }
static inline uint8_t ows_client_ready_mask(const struct ows_client *c) { return c->state == OWS_READY ? c->ready : 0; }
static inline int32_t ows_client_code(const struct ows_client *c) { return c->code; }

static inline int ows_client_send_begin(struct ows_client *c, double now) {
    struct ph_own_begin *b = &c->out.b; memset(b, 0, sizeof *b);
    ows_hdr(&b->h, PH_OWN_BEGIN, sizeof *b, c->slug, c->token);
    b->gen = c->gen; b->tiles = OWS_TILES; b->fmt = OWS_FMT_BC7; b->tile_w = OWS_TILE_W; b->tile_h = OWS_TILE_H;
    b->chunk = OWS_CHUNK; b->tile_bytes = OWS_TILE_BYTES; memcpy(b->hash, c->hash, sizeof b->hash);
    c->last_poll = now;
    return c->send(c->ctx, b, sizeof *b);
}
static inline void ows_client_send_cancel(struct ows_client *c, double now) {
    struct ph_own_cancel *x = &c->out.x; memset(x, 0, sizeof *x);
    ows_hdr(&x->h, PH_OWN_CANCEL, sizeof *x, c->slug, c->token);
    x->gen = c->cancel_gen;
    c->last_poll = now; c->cancel_tries++;
    c->send(c->ctx, x, sizeof *x);
}
static inline void ows_client_start(struct ows_client *c, double now) {   // (a fresh gen for the bytes held)
    if (!++c->gen) c->gen = 1;
    c->state = OWS_SENDING; c->acked = 0; c->ready = 0; c->code = 0; c->host_state = OWS_S_NONE;
    c->seq = 0;
    memset(c->have, 0, sizeof c->have); memset(c->pending, 0, sizeof c->pending);
    c->heard = now;
    ows_client_send_begin(c, now);
}

// Every ack: the app's registration and the host's caps. A new token (the host dropped the old run) starts the
// snapshot in flight again; losing the cap (or the registration) stops it.
static inline void ows_client_identity(struct ows_client *c, const char *slug, uint32_t token, uint32_t caps,
                                       int registered, double now) {
    int changed = token != c->token || strncmp(slug, c->slug, sizeof c->slug - 1) || !registered;
    memset(c->slug, 0, sizeof c->slug); strncpy(c->slug, slug, sizeof c->slug - 1);
    c->token = token; c->caps = caps; c->registered = registered;
    if (!ows_client_supported(c)) {
        if (c->state != OWS_IDLE && c->state != OWS_FAILED) { c->state = OWS_FAILED; c->code = OWS_C_NOHOST; c->ready = 0; }
        return;
    }
    if (!changed) return;
    if (c->state == OWS_CANCELLING) c->state = OWS_IDLE;   // (the old run's stage goes with it)
    else if (c->state == OWS_SENDING || c->state == OWS_WAITING || c->state == OWS_READY ||
             (c->state == OWS_FAILED && c->code == OWS_C_NOHOST && c->gen)) ows_client_start(c, now);   // (same bytes, new gen)
}

// A new snapshot (OWS_BYTES: eight 256 x 256 BC7 tiles). Replaces the one before (the host releases it). Returns
// its gen (> 0), or OWS_E_OLDHOST (a host without PH_CAP_OWNED: nothing sent) / OWS_E_NOAPP (not registered).
static inline int64_t ows_client_begin(struct ows_client *c, const uint8_t *tiles, double now) {
    if (!tiles) return OWS_E_ARG;
    if (!c->registered) return OWS_E_NOAPP;
    if (!(c->caps & PH_CAP_OWNED)) return OWS_E_OLDHOST;
    memcpy(c->tiles, tiles, OWS_BYTES);
    for (int i = 0; i < OWS_TILES; i++) c->hash[i] = ows_hash(c->tiles + (size_t)i * OWS_TILE_BYTES, OWS_TILE_BYTES);
    ows_client_start(c, now);
    return c->gen;
}

// Stop showing it (the phone closed, the app stops): ready drops at once, the host is told until it answers.
static inline void ows_client_close(struct ows_client *c, double now) {
    if (c->state == OWS_IDLE || c->state == OWS_CANCELLING) return;
    c->ready = 0; c->acked = 0;
    if (!ows_client_supported(c)) { c->state = OWS_IDLE; return; }   // (no host stage can exist)
    c->state = OWS_CANCELLING; c->cancel_gen = c->gen; c->cancel_tries = 0;
    ows_client_send_cancel(c, now);
}

static inline int ows_client_pending_any(const struct ows_client *c) {
    for (int i = 0; i < OWS_CHUNKS / 32; i++) if (c->pending[i]) return 1;
    return 0;
}

// A datagram from the host: 1 if it was a STATUS for this app (used or ignored as stale), 0 if not one of these.
static inline int ows_client_receive(struct ows_client *c, const void *msg, size_t n, double now) {
    const struct ph_own_status *s = msg;
    if (n < sizeof *s || s->h.ver != PH_VER || s->h.type != PH_OWN_STATUS) return 0;
    if (s->h.token != c->token || strncmp(s->h.slug, c->slug, sizeof c->slug - 1)) return 1;   // (another run's)
    if (c->state == OWS_CANCELLING) {
        if (s->gen == c->cancel_gen && (s->state == OWS_S_CANCELLED || s->state == OWS_S_NONE || s->state == OWS_S_NOAPP))
            c->state = OWS_IDLE;
        return 1;   // (a READY for the cancelled gen is stale)
    }
    if (c->state == OWS_IDLE || s->gen != c->gen) return 1;
    if (c->seq && !ows_newer(s->seq, c->seq)) return 1;   // (an older status, late)
    c->seq = s->seq; c->heard = now; c->host_state = s->state;
    switch (s->state) {
    case OWS_S_RECEIVING:
        if (c->state != OWS_SENDING) { c->state = OWS_SENDING; c->ready = 0; }   // (e.g. the host lost its stage)
        memcpy(c->have, s->have, sizeof c->have);
        c->acked = 1;
        // what it still misses goes out from the next tick - unless a burst is still going (then after it: the
        // status that answers the poll sent once the burst is done)
        if (!ows_client_pending_any(c)) for (int i = 0; i < OWS_CHUNKS / 32; i++) c->pending[i] = ~c->have[i];
        break;
    case OWS_S_PROVIDING: case OWS_S_BUSY:
        if (s->code == OWS_C_NOSTAGE) { c->state = OWS_SENDING; c->acked = 0; break; }   // (BEGIN again after a poll)
        c->state = OWS_WAITING; c->ready = 0;
        memset(c->pending, 0, sizeof c->pending);
        break;
    case OWS_S_READY:
        c->state = OWS_READY; c->ready = s->ready;
        memset(c->pending, 0, sizeof c->pending);
        break;
    case OWS_S_NONE:   // the host forgot it (its stage timed out): send it again
        ows_client_start(c, now);
        break;
    default:           // FAILED, STALE, NOAPP, CANCELLED (not ours)
        c->state = OWS_FAILED; c->ready = 0; c->code = s->state == OWS_S_FAILED ? s->code : OWS_C_REFUSED;
        if (s->state == OWS_S_NOAPP) c->code = OWS_C_NOHOST;
        break;
    }
    return 1;
}

// Once per loop: at most OWS_BURST chunks, else a poll when it's due.
static inline void ows_client_tick(struct ows_client *c, double now) {
    if (c->state == OWS_CANCELLING) {
        if (now - c->last_poll >= OWS_POLL_S) {
            if (c->cancel_tries >= OWS_CANCEL_TRIES) c->state = OWS_IDLE;
            else ows_client_send_cancel(c, now);
        }
        return;
    }
    if (c->state != OWS_SENDING && c->state != OWS_WAITING && c->state != OWS_READY) return;
    if (now - c->heard > OWS_SILENT_S) { c->state = OWS_FAILED; c->code = OWS_C_NOHOST; c->ready = 0; return; }
    if (c->state == OWS_SENDING && c->acked && ows_client_pending_any(c)) {
        int sent = 0;
        for (int k = 0; k < OWS_CHUNKS && sent < OWS_BURST; k++) {
            if (!(c->pending[k / 32] >> (k % 32) & 1)) continue;
            struct ph_own_chunk *m = &c->out.c;
            ows_hdr(&m->h, PH_OWN_CHUNK, sizeof *m, c->slug, c->token);
            m->gen = c->gen; m->tile = (uint8_t)(k / OWS_TILE_CHUNKS); m->idx = (uint8_t)(k % OWS_TILE_CHUNKS);
            m->pad[0] = m->pad[1] = 0; m->n = OWS_CHUNK; m->pad2 = 0;
            memcpy(m->data, c->tiles + (size_t)k * OWS_CHUNK, OWS_CHUNK);
            if (c->send(c->ctx, m, sizeof *m) < 0) break;   // (socket full: the rest next tick)
            c->pending[k / 32] &= ~(1u << (k % 32));
            sent++;
        }
        if (ows_client_pending_any(c)) return;
        c->last_poll = now;   // (the poll after the burst, next tick at the earliest)
        return;
    }
    double every = c->state == OWS_READY ? OWS_KEEP_S : OWS_POLL_S;
    if (now - c->last_poll >= every) ows_client_send_begin(c, now);
}
