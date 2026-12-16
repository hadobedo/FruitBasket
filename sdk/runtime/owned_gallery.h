// owned_gallery.h - an ows_provider (owned_surface_host.h) that shows one static snapshot in the game's gallery as the
// eight dictionaries fruitbasket_s0..7, through the gallery's own submit / retire / snapshot requests (the ones
// owntex.asm already makes for the home icons). Experimental, opt-in: only owned_gallery_provider.h includes it
// (make -C sdk owned OWNED_PORTRAIT_PROVIDER=runtime/owned_gallery_provider.h); phoned.elf never has it.
//
// This file never touches the game. Everything it knows about the gallery comes through struct og_gallery (below),
// which owned_gallery_provider.h backs with owntex.c's existing pieces: a staging slot + receipt per surface (as ot_slot /
// ot_record), ot_dds, ot_post on the shared native-call channel, and the locked snapshot (ot_snapshot). Rules:
//   - one snapshot at a time (the foreground one). A second submit, or one while the last one is still being
//     released, is answered OWS_P_BUSY (the host asks again).
//   - static only: a slot's staging is written once per submit, never while any gallery entry still points at it.
//     A new snapshot means the old eight are retired and gone first. There is no in-place update.
//   - READY bits only for entries the gallery published (state 9, the expected shape, the dictionary holding that
//     texture); the host says READY once all eight are confirmed.
//   - icons first: nothing is submitted unless every surface still to go fits next to the free entries the home
//     icons still want (og_view.icons_wanted), and a held snapshot gives its entries back (reported lost) when icons
//     are short of entries. Snapshots and retirements don't wait for the icons (that kept the entries they wait for).
//   - release (cancel, replace, app gone, loss): every slot of it is retired, whether only queued or decoded, and
//     cleared once the gallery has let go. Nothing new is accepted until then.
//   - at most one gallery request per og_tick, and none at all while idle.
//   - every request carries a fresh serial: a snapshot answer or receipt from before a reset never counts.
//
// Wiring: host.c's FB_OWNED_PORTRAIT build takes a provider header (OWNED_PORTRAIT_PROVIDER=path/provider.h) that
// defines fb_owned_provider(now), asked once per loop before ows_host_tick. owned_gallery_provider.h is that header:
// og_init once, og_reset when the game or session changes, og_tick on every call (also while it answers NULL, so a
// released snapshot keeps retiring), and og_provider(&og) only while the gallery adapter is usable (icons on, owntex
// not blocked, the inventory trusted, room for the staging, the gallery manager there).
// A NULL answer makes host.c release the snapshot first (og keeps retiring it while og_tick still runs).
// og itself never waits: draining at exit is the provider's (owned_gallery_provider.h fb_owned_stop, called by host.c
// once at a normal stop: og_tick in a bounded loop while it still owns the channel).
// host.c calls fb_owned_provider BEFORE ot_tick, so the ops step aside for the icons where it matters: a submit
// answers 0 (not now) while owntex has a snapshot out or an icon on its way or wanting an entry (owntex.c
// ot_gallery_turn); og's own snapshots and retirements go on.
#pragma once
#include <stdint.h>
#include <string.h>
#include "owned_surface_host.h"

#define OG_SLOTS   OWS_TILES     // tile i = fruitbasket_s<i>
#define OG_ENTRIES 64            // the gallery's entry list (owntex.asm checks it)
#define OG_ACTIVE  128           // the gallery's active-handle list
#define OG_INVALID 0x3fffffu     // no handle (owntex.c OT_INVALID)
#define OG_DDS     65664u        // what the gallery is given per slot: DDS header + one tile (owntex.c OT_DDS)
#ifndef OG_PERIOD_S
#define OG_PERIOD_S  0.04        // og_tick works at most this often (owntex.c: .04)
#endif
#ifndef OG_REFRESH_S
#define OG_REFRESH_S 1.0         // a READY snapshot is looked at again this often (a loss is reported)
#endif
#ifndef OG_ANSWER_S
#define OG_ANSWER_S  5.0         // a snapshot request unanswered this long is asked again (new serial)
#endif
#ifndef OG_LOAD_S
#define OG_LOAD_S    30.0        // not all eight confirmed by then: lost (released, the app may BEGIN again)
#endif
#ifndef OG_BACKOFF_S
#define OG_BACKOFF_S 0.5         // after a refused submit (no free entry yet) or retirement (still working)
#endif

// The names and their keys (phonekit picture.key, game.joaat), as sdk/layout/phonekit/portrait.py's OWNED_SLOTS.
// tests/owned_gallery_test.py checks them against phonekit and against the icon names.
static const struct { char name[16]; uint64_t key; uint32_t member; } OG_NAMES[OG_SLOTS] = {
    {"fruitbasket_s0", 0xffcccdd66994bd88ull, 0xa768cf27u}, {"fruitbasket_s1", 0xbe0ff09265992be7ull, 0x925fa515u},
    {"fruitbasket_s2", 0xd8fec4a9a6ffe3adull, 0x83210698u}, {"fruitbasket_s3", 0x306d228b7bfd4a98ull, 0x6df0dc38u},
    {"fruitbasket_s4", 0x21af73ffe4a9712bull, 0x58b2b1bcu}, {"fruitbasket_s5", 0xc4153b39a0f3a310ull, 0x26d44e04u},
    {"fruitbasket_s6", 0x3ea7abd65d9dca5cull, 0x12ca25f0u}, {"fruitbasket_s7", 0x0e4db9d8f41173c2ull, 0x0371873fu},
};

// A slot's receipt, as the gallery adapter left it (owntex.c struct ot_record's fields).
struct og_receipt {
    uint32_t serial;    // the submit's serial (0: no receipt)
    int32_t result;     // -1 not run, 4 queued (index valid), else refused (-7 no free entry / tracking node)
    int32_t index;      // the gallery entry
    int32_t retired;    // 0, 1 retired (the worker frees it), negative refused (-9 still working, -10 handle missing)
    uint32_t handle;    // the published handle once known (OG_INVALID before)
};
// One gallery entry from the locked snapshot (owntex.c struct ot_entry's fields that matter here).
struct og_entry {
    uint32_t state;     // 2 queued, 5..8 working (6, 7: decode failed), 9 published, 10 free
    uint32_t kind, format, width, height, mips, handle, worker, index;
    uint64_t key;
    uint8_t retire;     // flagged for the worker to free
    uint8_t borrowed;   // the input is borrowed (ours always is)
    int8_t slot;        // its input is slot k's staging (0..7), else -1 (the game's own, an icon's)
    uint8_t member_ok;  // state 9: the dictionary with this key holds exactly this texture (owntex.c ot_member)
};
struct og_view {
    uint32_t serial;              // the snapshot request this answers
    uint64_t manager;             // the gallery's identity (0: none). Entries die with it.
    int active;                   // handles tracked (owntex.c: snapshot.r.index)
    int icons_wanted;             // free entries the home icons still need (painted slots with no receipt yet)
    uint8_t named[OG_SLOTS];      // fruitbasket_s<k> still in the game's name map or active list (1 also if unsure)
    struct og_receipt r[OG_SLOTS];
    struct og_entry e[OG_ENTRIES];
};

// What phoned supplies. Posts go on the one native-call channel the icons use: 1 posted, 0 not now (channel busy,
// nothing left behind), negative: the adapter can't go on (og stops making requests until og_reset).
// A request runs before the channel takes the next one, so a snapshot answered after a post has seen it run.
struct og_gallery {
    // Request a locked snapshot under serial.
    int (*snapshot)(void *ctx, uint32_t serial);
    // Its answer: 1 v filled (receipts read now, after the snapshot), 0 not answered yet, negative broken.
    int (*view)(void *ctx, uint32_t serial, struct og_view *v);
    // Write tile (OWS_TILE_BYTES, as owntex.c ot_dds takes an icon) as slot k's DDS, read it back, write a fresh
    // receipt {serial, result -1, index -1, handle OG_INVALID, the manager's identity, fruitbasket_s<k>} and post the
    // submit. og only calls it when no entry points at slot k's staging. 0: the receipt is withdrawn (serial 0).
    int (*submit)(void *ctx, int k, uint32_t serial, const uint8_t *tile);
    // Post the retirement of slot k's receipt.
    int (*retire)(void *ctx, int k, uint32_t serial);
    // Write back slot k's receipt fields og changes: serial (0 = cleared), retired (refusal re-armed), handle. 0 ok.
    int (*commit)(void *ctx, int k, const struct og_receipt *r);
    // A fresh request serial (phoned: session_new()); NULL: og counts its own.
    uint32_t (*serial)(void *ctx);
    void *ctx;
};

struct og {
    const struct og_gallery *g;
    struct ows_provider p;
    // the held (foreground) snapshot: stage < 0 none. tiles: the host's, valid until release.
    int stage; uint32_t gen; const uint8_t *tiles;
    int lost, draining, broken;
    uint8_t ready;
    double now, next, refresh, load_until, hold_until, asked;
    uint64_t manager;              // the gallery our receipts belong to
    uint32_t counter, snap;        // snap: the snapshot request outstanding (0: none)
    struct og_receipt r[OG_SLOTS]; // ours (serial 0: slot free)
    struct og_view v;
    // counts, for logs and tests
    int submits, retires, snapshots, refusals, cleared, yields;
    const char *why;               // the last loss / stop reason
};

static inline uint32_t og_serial(struct og *o) {
    uint32_t s = o->g->serial ? o->g->serial(o->g->ctx) : 0;
    if (!s) { if (!++o->counter) o->counter = 1; s = o->counter; }
    return s;
}
static inline int og_held(const struct og *o) { return o->stage >= 0; }
static inline int og_receipts(const struct og *o) {
    int n = 0;
    for (int k = 0; k < OG_SLOTS; k++) n += o->r[k].serial != 0;
    return n;
}
static inline void og_lose(struct og *o, const char *why) {   // the held snapshot goes (poll says lost, host releases)
    if (og_held(o) && !o->lost) o->why = why;
    o->lost = 1; o->ready = 0;
    if (og_receipts(o)) o->draining = 1;
}
static inline void og_break(struct og *o, const char *why) {  // no more requests until og_reset
    o->broken = 1; o->why = why; o->ready = 0;
    if (og_held(o)) o->lost = 1;
}
static inline int og_clear(struct og *o, int k) {
    struct og_receipt c = o->r[k]; c.serial = 0;
    if (o->g->commit(o->g->ctx, k, &c)) { og_break(o, "receipt clear failed"); return -1; }
    memset(&o->r[k], 0, sizeof o->r[k]); o->ready &= (uint8_t)~(1u << k);
    o->cleared++;
    return 0;
}

// ---- the provider (owned_surface_host.h calls these) ----
static inline int og_p_submit(void *ctx, int stage, const char *slug, uint32_t gen, const uint8_t *tiles) {
    struct og *o = ctx; (void)slug;
    if (o->broken) return -1;
    if (og_held(o) || o->draining || og_receipts(o)) return OWS_P_BUSY;   // (one at a time, the last one fully gone)
    o->stage = stage; o->gen = gen; o->tiles = tiles;
    o->lost = 0; o->ready = 0; o->why = NULL;
    o->load_until = o->now + OG_LOAD_S; o->hold_until = 0; o->next = 0;
    return OWS_P_OK;
}
static inline int og_p_poll(void *ctx, int stage, uint32_t gen) {
    struct og *o = ctx;
    if (!og_held(o) || o->stage != stage || o->gen != gen || o->lost || o->broken) return -1;
    return o->ready;
}
static inline void og_p_release(void *ctx, int stage, uint32_t gen) {
    struct og *o = ctx;
    if (!og_held(o) || o->stage != stage || o->gen != gen) return;
    o->stage = -1; o->tiles = NULL; o->ready = 0; o->lost = 0;
    o->draining = og_receipts(o) != 0; o->next = 0;
}

static inline void og_init(struct og *o, const struct og_gallery *g) {
    memset(o, 0, sizeof *o);
    o->g = g; o->stage = -1;
    o->p = (struct ows_provider){og_p_submit, og_p_poll, og_p_release, o};
}
static inline const struct ows_provider *og_provider(struct og *o) { return &o->p; }

// The gallery's entries are gone (the game went, the manager was torn down): forget every receipt without asking the
// gallery, drop any answer still on its way, report the held snapshot lost. Also the way out of og_break.
static inline void og_reset(struct og *o) {
    memset(o->r, 0, sizeof o->r);
    o->snap = 0; o->manager = 0; o->draining = 0; o->broken = 0; o->ready = 0; o->next = 0; o->hold_until = 0;
    if (og_held(o)) { o->lost = 1; o->why = "reset"; }
}

static inline int og_queued(const struct og_view *v, int k) {   // an entry still has its name or its staging
    for (int i = 0; i < OG_ENTRIES; i++)
        if (v->e[i].state != 10 && (v->e[i].key == OG_NAMES[k].key || v->e[i].slot == k)) return 1;
    return 0;
}

// One snapshot answer: receipts and entries against what we hold. At most one request posted.
static inline void og_reconcile(struct og *o) {
    struct og_view *v = &o->v;
    const struct og_gallery *g = o->g;
    int free = 0, retire = -1;
    for (int i = 0; i < OG_ENTRIES; i++) free += v->e[i].state == 10;
    if (!v->manager || (o->manager && v->manager != o->manager)) {
        // A new (or no) gallery: the old entries died with the old one, and every request posted before this answer
        // has run, so no receipt can come to life again. Clear them without retiring.
        if (og_receipts(o)) og_lose(o, "gallery replaced");
        for (int k = 0; k < OG_SLOTS; k++) if (o->r[k].serial && og_clear(o, k)) return;
        o->draining = 0;
    }
    o->manager = v->manager;
    if (!v->manager) return;
    for (int k = 0; k < OG_SLOTS; k++) {
        struct og_receipt *r = &o->r[k];
        const struct og_receipt *c = &v->r[k];
        uint8_t bit = (uint8_t)(1u << k);
        if (!r->serial) continue;
        if (c->serial != r->serial || (r->result == 4 && (c->result != 4 || c->index != r->index)) ||
            (r->handle != OG_INVALID && c->handle != r->handle)) return og_break(o, "receipt changed");
        r->result = c->result; r->index = c->index; r->retired = c->retired; r->handle = c->handle;
        if (r->result == -1) return og_break(o, "submission unconfirmed");   // (the channel ran it before this answer)
        if (r->result != 4) {
            o->refusals++;
            if (r->index != -1) return og_break(o, "unexpected queue result");
            int32_t why = r->result;
            if (og_clear(o, k)) return;
            if (why == -7 || why == -2) o->hold_until = o->now + OG_BACKOFF_S;   // (no room yet)
            else og_lose(o, "submit refused");
            continue;
        }
        if ((unsigned)r->index >= OG_ENTRIES) return og_break(o, "invalid queue index");
        const struct og_entry *e = &v->e[r->index];
        int mine = e->state != 10 && e->key == OG_NAMES[k].key && e->slot == k && e->index == (uint32_t)r->index;
        if (!mine || r->retired == 1) {   // retired (or gone): the slot is free once the gallery has let go
            o->ready &= (uint8_t)~bit;
            if (!mine && r->retired != 1 && og_held(o) && !o->lost) og_lose(o, "entry gone");
            if (og_queued(v, k) || v->named[k]) continue;
            if (og_clear(o, k)) return;
            continue;
        }
        if (e->borrowed != 1 || (e->state != 2 && (e->state < 5 || e->state > 9))) return og_break(o, "entry changed");
        if (e->state == 9 && r->handle == OG_INVALID && e->handle != OG_INVALID) {
            r->handle = e->handle;   // (the adapter only retires with the handle the game published)
            if (g->commit(g->ctx, k, r)) return og_break(o, "receipt write failed");
        }
        if (r->retired < 0) {        // refused (still working, handle missing): ask again later
            r->retired = 0; o->hold_until = o->now + OG_BACKOFF_S;
            if (g->commit(g->ctx, k, r)) return og_break(o, "receipt write failed");
        }
        if (e->state == 6 || e->state == 7) og_lose(o, "decode failed");
        if (o->draining || o->lost || !og_held(o)) {
            o->ready &= (uint8_t)~bit;
            if (retire < 0 && e->state >= 6 && !e->worker && !e->retire && o->now >= o->hold_until) retire = k;
            continue;
        }
        if (e->state != 9 || e->worker || e->retire) { o->ready &= (uint8_t)~bit; continue; }
        if (e->kind != 2 || e->format != OWS_FMT_BC7 || e->width != OWS_TILE_W || e->height != OWS_TILE_H ||
            e->mips != 1 || !e->member_ok) {
            og_lose(o, "dictionary mismatch");
            if (retire < 0 && !e->worker && !e->retire) retire = k;
            continue;
        }
        o->ready |= bit;
    }
    if (o->draining && !og_receipts(o)) o->draining = 0;   // (all of the last snapshot gone)

    if (og_held(o) && !o->lost) {
        int left = 0;
        for (int k = 0; k < OG_SLOTS; k++) left += !o->r[k].serial;
        if (v->icons_wanted > 0 && free < v->icons_wanted && og_receipts(o)) {
            o->yields++; og_lose(o, "icons need the entries");
        } else if (left && retire < 0 && o->now >= o->hold_until && free - v->icons_wanted >= left && v->active < OG_ACTIVE) {
            for (int k = 0; k < OG_SLOTS; k++) {
                if (o->r[k].serial || og_queued(v, k) || v->named[k]) continue;
                uint32_t s = og_serial(o);
                int p = g->submit(g->ctx, k, s, o->tiles + (size_t)k * OWS_TILE_BYTES);
                if (p < 0) return og_break(o, "staging failed");
                if (p > 0) {
                    o->r[k] = (struct og_receipt){.serial = s, .result = -1, .index = -1, .handle = OG_INVALID};
                    o->submits++;
                }
                return;   // (one request per pass, posted or not)
            }
        }
    }
    if (o->lost && og_receipts(o)) o->draining = 1;
    if (retire >= 0) {
        int p = g->retire(g->ctx, retire, o->r[retire].serial);
        if (p < 0) return og_break(o, "retire post failed");
        if (p > 0) o->retires++;
    }
}

// Once per loop (the provider calls it from fb_owned_provider, before the icons' ot_tick). Idle (nothing held, nothing to release) costs nothing.
static inline void og_tick(struct og *o, double now) {
    o->now = now;
    if (o->broken || now < o->next) return;
    if (!og_held(o) && !o->draining && !og_receipts(o)) { o->snap = 0; return; }
    o->next = now + OG_PERIOD_S;
    const struct og_gallery *g = o->g;
    if (og_held(o) && !o->lost && o->ready != OWS_ALL && now >= o->load_until) og_lose(o, "not confirmed in time");
    if (!o->snap) {
        int quiet = og_held(o) && !o->lost && o->ready == OWS_ALL && !o->draining;
        if (quiet && now < o->refresh) return;
        uint32_t s = og_serial(o);
        int p = g->snapshot(g->ctx, s);
        if (p < 0) return og_break(o, "snapshot post failed");
        if (p > 0) { o->snap = s; o->asked = now; o->snapshots++; }
        return;
    }
    int r = g->view(g->ctx, o->snap, &o->v);
    if (r < 0) return og_break(o, "snapshot read failed");
    if (r == 0) { if (now - o->asked > OG_ANSWER_S) o->snap = 0; return; }   // (asked again; a late answer is ignored)
    if (o->v.serial != o->snap) { o->snap = 0; return; }
    o->snap = 0;
    og_reconcile(o);
    if (og_held(o) && !o->lost && o->ready == OWS_ALL) o->refresh = now + OG_REFRESH_S;
}
