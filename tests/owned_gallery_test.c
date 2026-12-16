// owned_gallery_test.c - sdk/runtime/owned_gallery.h behind the real owned_surface protocol: apps (owned_surface_client.h)
// -> phoned's end (owned_surface_host.h) -> og (the provider) -> a simulated gallery.
//
// The gallery here follows the rules owntex.asm and tests/owntex_test.c / the 8-surface desktop proof established for
// the real one: one native call on the channel at a time, run by the script hook; submit takes a free entry (state 2)
// or refuses (-7 no free entry or tracking node, -5 the name is still there); the worker decodes the staged DDS
// (state 9, the texture is a copy of the staging as it was then) or fails (6); retire refuses an entry that is still
// working (-9) or without the published handle (-10), else flags it and the worker frees it (10) later. Entries die
// with their manager. The game's own pictures hold the top of the list.
//
// Every step checks: at most one gallery request per og_tick, a slot's staging is never written or cleared while an
// entry still points at it, the host's tiles are only read while that snapshot is held, and READY only ever covers
// eight published textures holding exactly the app's eight tiles.
// Built and run by tests/owned_gallery_test.py.
#include <stdio.h>
#include <stdlib.h>
#include "owned_surface_client.h"
#include "owned_gallery.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s: ", __func__, __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
#define MUST(c, ...) do { if (!(c)) { fprintf(stderr, "FATAL %s:%d: %s: ", __func__, __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static double now;
#define DT 0.01   // one loop: 10 ms

// ---- the app's pictures: tile t of seed s ----
static uint64_t xs(uint64_t *x) { *x ^= *x << 13; *x ^= *x >> 7; *x ^= *x << 17; return *x; }
static void draw_tile(uint8_t *p, uint32_t seed, int t) {
    uint64_t x = 0x9E3779B97F4A7C15ull * (seed * 8u + (unsigned)t + 1);
    for (size_t i = 0; i < OWS_TILE_BYTES; i += 8) { uint64_t v = xs(&x); memcpy(p + i, &v, 8); }
}
static uint8_t snap_buf[OWS_BYTES];
static const uint8_t *draw(uint32_t seed) {
    for (int t = 0; t < OWS_TILES; t++) draw_tile(snap_buf + (size_t)t * OWS_TILE_BYTES, seed, t);
    return snap_buf;
}

// ---- the simulated gallery ----
enum { P_NONE, P_SNAP, P_SUBMIT, P_RETIRE };
struct sent { uint32_t state, kind, format, width, height, mips, handle, worker, index; uint64_t key;
              uint8_t retire, borrowed; int8_t slot; int delay, fail, freeing; uint8_t tex[OWS_TILE_BYTES]; };
static struct sim {
    uint64_t manager; int foreign, nodes, hook, decode, icons_wanted, worker_on_retire, fail_slot, broken_commit;
    struct sent e[OG_ENTRIES];
    struct og_receipt rec[OG_SLOTS];
    uint8_t staging[OG_SLOTS][OWS_TILE_BYTES];
    struct { int op, k; uint32_t serial; } post;
    uint32_t snap_serial; int snap_done; struct og_view snapv;
    uint32_t serials;
    // counts
    int replay; struct og_view old;
    int submits_run, retires_run, refused7, refused9, posts, posts_tick, overwrite, clear_live, tiles_misuse;
} S;
static struct og og;
static struct ows_host host;

static void sim_reset_entry(int i) { memset(&S.e[i], 0, sizeof S.e[i]); S.e[i].state = 10; S.e[i].index = UINT32_MAX;
                                     S.e[i].handle = OG_INVALID; S.e[i].slot = -1; }
static void sim_occupy(int n) {   // the game's own pictures: the top n entries, published
    S.foreign = n;
    for (int i = 0; i < OG_ENTRIES; i++) {
        if (i < OG_ENTRIES - n) { if (S.e[i].key >= 0x5eed0000ull && S.e[i].key < 0x5eed0100ull) sim_reset_entry(i); continue; }
        if (S.e[i].state != 10 && S.e[i].slot >= 0) continue;   // (keep ours: test setups never overlap them)
        S.e[i] = (struct sent){.state = 9, .key = 0x5eed0000ull + i, .index = i, .handle = OG_INVALID, .slot = -1};
    }
}
static void sim_rebuild(void) {   // the manager is torn down and built again: every entry dies with it
    S.manager += 0x1000;
    for (int i = 0; i < OG_ENTRIES; i++) sim_reset_entry(i);
    S.post.op = P_NONE;   // (what was posted against the old one: the adapter refuses a stale manager)
    sim_occupy(S.foreign);
}
static int surf_alive(int k) {
    for (int i = 0; i < OG_ENTRIES; i++) if (S.e[i].state != 10 && (S.e[i].slot == k || S.e[i].key == OG_NAMES[k].key)) return 1;
    return 0;
}
static int surf_entries(void) { int n = 0; for (int k = 0; k < OG_SLOTS; k++) n += surf_alive(k); return n; }

static int g_snapshot(void *ctx, uint32_t serial) {
    (void)ctx;
    S.posts_tick++;
    if (S.post.op || !S.manager) return 0;
    S.post.op = P_SNAP; S.post.serial = serial; S.posts++;
    return 1;
}
static int g_view(void *ctx, uint32_t serial, struct og_view *v) {
    (void)ctx;
    if (S.replay) { S.replay = 0; *v = S.old; memcpy(v->r, S.rec, sizeof v->r); return 1; }   // (an adapter handing back an old answer)
    if (!S.snap_done || S.snap_serial != serial) return 0;
    *v = S.snapv;
    memcpy(v->r, S.rec, sizeof v->r);   // receipts read now, after the snapshot (as owntex.c)
    v->icons_wanted = S.icons_wanted;
    return 1;
}
static int g_submit(void *ctx, int k, uint32_t serial, const uint8_t *tile) {
    (void)ctx;
    // the tiles are the host stage's, while og holds that stage
    const struct ows_stage *st = og.stage >= 0 ? &host.st[og.stage] : NULL;
    if (!st || tile != st->buf + (size_t)k * OWS_TILE_BYTES || og.tiles != st->buf) S.tiles_misuse++;
    if (surf_alive(k)) S.overwrite++;   // (an entry still points at the staging, or holds the name)
    S.posts_tick++;   // (the real adapter stages 64 KiB before it can post: every call counts)
    if (S.post.op) return 0;
    memcpy(S.staging[k], tile, OWS_TILE_BYTES);
    S.rec[k] = (struct og_receipt){.serial = serial, .result = -1, .index = -1, .handle = OG_INVALID};
    S.post.op = P_SUBMIT; S.post.k = k; S.post.serial = serial; S.posts++;
    return 1;
}
static int g_retire(void *ctx, int k, uint32_t serial) {
    (void)ctx;
    S.posts_tick++;
    if (S.post.op) return 0;
    S.post.op = P_RETIRE; S.post.k = k; S.post.serial = serial; S.posts++;
    return 1;
}
static int g_commit(void *ctx, int k, const struct og_receipt *r) {
    (void)ctx;
    if (S.broken_commit) return -1;
    if (!r->serial && surf_alive(k) && S.manager == og.manager) S.clear_live++;
    S.rec[k].serial = r->serial; S.rec[k].retired = r->retired; S.rec[k].handle = r->handle;
    return 0;
}
static uint32_t g_serial(void *ctx) { (void)ctx; return 0x7000u + ++S.serials; }
static const struct og_gallery G = {g_snapshot, g_view, g_submit, g_retire, g_commit, g_serial, NULL};

static void sim_pump(void) {   // the script hook runs the posted call
    if (!S.hook || !S.post.op) return;
    int op = S.post.op, k = S.post.k; uint32_t serial = S.post.serial;
    S.post.op = P_NONE;
    if (op == P_SNAP) {
        struct og_view *v = &S.snapv; memset(v, 0, sizeof *v);
        v->serial = serial; v->manager = S.manager;
        for (int i = 0; i < OG_ENTRIES; i++) {
            const struct sent *e = &S.e[i];
            v->e[i] = (struct og_entry){.state = e->state, .kind = e->kind, .format = e->format, .width = e->width,
                .height = e->height, .mips = e->mips, .handle = e->handle, .worker = e->worker, .index = e->index,
                .key = e->key, .retire = e->retire, .borrowed = e->borrowed, .slot = e->slot,
                .member_ok = e->state == 9 && e->slot >= 0};
            v->active += e->state == 9 && e->slot >= 0;
        }
        for (int k2 = 0; k2 < OG_SLOTS; k2++) v->named[k2] = 0;
        for (int i = 0; i < OG_ENTRIES; i++) for (int k2 = 0; k2 < OG_SLOTS; k2++)
            if (S.e[i].state == 9 && S.e[i].key == OG_NAMES[k2].key) v->named[k2] = 1;
        S.snap_serial = serial; S.snap_done = 1;
        return;
    }
    struct og_receipt *r = &S.rec[k];
    if (r->serial != serial) return;   // (withdrawn)
    if (op == P_SUBMIT) {
        int i = -1;
        for (int j = 0; j < OG_ENTRIES; j++) if (S.e[j].state != 10 && S.e[j].key == OG_NAMES[k].key) { r->result = -5; return; }
        for (int j = 0; j < OG_ENTRIES && i < 0; j++) if (S.e[j].state == 10) i = j;
        if (i < 0 || !S.nodes) { r->result = -7; S.refused7++; return; }
        S.e[i] = (struct sent){.state = 2, .key = OG_NAMES[k].key, .index = i, .handle = OG_INVALID, .borrowed = 1,
                               .slot = (int8_t)k, .delay = S.decode, .fail = S.fail_slot == k};
        r->result = 4; r->index = i; S.submits_run++;
        return;
    }
    struct sent *e = &S.e[r->index];
    if (r->result != 4 || e->key != OG_NAMES[k].key || e->slot != k) { r->retired = -2; return; }
    if (S.worker_on_retire) { S.worker_on_retire--; r->retired = -9; S.refused9++; return; }
    if (e->state < 6 || e->worker) { r->retired = -9; S.refused9++; return; }
    if (e->state == 9 && r->handle != e->handle) { r->retired = -10; return; }
    e->retire = 1; r->retired = 1; S.retires_run++;
}
static void sim_worker(void) {
    for (int i = 0; i < OG_ENTRIES; i++) {
        struct sent *e = &S.e[i];
        if (e->slot < 0 || e->state == 10) continue;
        if (e->retire) { if (++e->freeing > 20) sim_reset_entry(i); continue; }   // (the worker frees it 0.2 s later)
        if (e->state == 2 && e->delay-- <= 0) {
            if (e->fail) { e->state = 6; continue; }
            e->state = 9; e->kind = 2; e->format = 0x62; e->width = e->height = 256; e->mips = 1;
            e->handle = (4u << 22) + (uint32_t)i;
            memcpy(e->tex, S.staging[e->slot], OWS_TILE_BYTES);   // the texture: the staging as it was now
        }
    }
}
// slot k's published texture holds tile k of seed
static int shown(int k, uint32_t seed) {
    static uint8_t want[OWS_TILE_BYTES];
    draw_tile(want, seed, k);
    for (int i = 0; i < OG_ENTRIES; i++)
        if (S.e[i].state == 9 && S.e[i].slot == k && S.e[i].key == OG_NAMES[k].key) return !memcmp(S.e[i].tex, want, sizeof want);
    return 0;
}
static int published_all(void) {
    for (int k = 0; k < OG_SLOTS; k++) {
        int ok = 0;
        for (int i = 0; i < OG_ENTRIES; i++) ok |= S.e[i].state == 9 && S.e[i].slot == k && !S.e[i].retire;
        if (!ok) return 0;
    }
    return 1;
}

// ---- the protocol: in-process datagram queues, the real message bytes both ways ----
#define QN 256
#define QB sizeof(struct ph_own_chunk)
struct q { int head, n; size_t len[QN]; int to[QN]; uint8_t msg[QN][QB]; };
static struct q to_host, to_apps;
struct appx { struct ows_client c; const char *slug; uint32_t token; int reg, id; uint32_t seed; };
static struct appx apps[2];
static void q_put(struct q *q, const void *m, size_t n, int to) {
    MUST(q->n < QN && n <= QB, "queue full");
    int i = (q->head + q->n++) % QN;
    memcpy(q->msg[i], m, n); q->len[i] = n; q->to[i] = to;
}
static int app_send(void *ctx, const void *msg, size_t len) { q_put(&to_host, msg, len, ((struct appx *)ctx)->id); return 0; }
static void host_reply(void *ctx, const struct sockaddr_in *to, const void *msg, size_t n) {
    (void)ctx; q_put(&to_apps, msg, n, ntohs(to->sin_port) - 1000);
}
static int app_ok(void *ctx, const char *slug, uint32_t token) {
    (void)ctx;
    for (int i = 0; i < 2; i++) if (apps[i].reg && apps[i].token == token && !strcmp(apps[i].slug, slug)) return 1;
    return 0;
}
static void deliver(void) {
    while (to_host.n) {
        int i = to_host.head; to_host.head = (to_host.head + 1) % QN; to_host.n--;
        struct sockaddr_in from = {.sin_family = AF_INET, .sin_port = htons((uint16_t)(1000 + to_host.to[i]))};
        ows_host_receive(&host, to_host.msg[i], to_host.len[i], &from, now);
    }
    while (to_apps.n) {
        int i = to_apps.head; to_apps.head = (to_apps.head + 1) % QN; to_apps.n--;
        ows_client_receive(&apps[to_apps.to[i]].c, to_apps.msg[i], to_apps.len[i], now);
    }
}

// ---- one loop ----
// (as host.c's FB_OWNED_PORTRAIT build: og ticks through fb_owned_provider, before the host's own tick)
static int ready_wrong, wrong_run, max_posts;   // ready_wrong: the longest run of loops READY was wrong
static void step(void) {
    now += DT;
    sim_pump(); sim_worker();
    for (int i = 0; i < 2; i++) if (apps[i].reg) ows_client_tick(&apps[i].c, now);
    deliver();
    S.posts_tick = 0;
    og_tick(&og, now);
    if (S.posts_tick > max_posts) max_posts = S.posts_tick;
    ows_host_tick(&host, now);
    deliver();
    // READY (the host's, and so the app's) covers eight published textures with exactly that app's tiles. A gallery
    // that drops them under og (the manager torn down) is noticed at og's next look: READY may outlive it that long.
    int any = 0;
    for (int i = 0; i < 2; i++) {
        if (!ows_client_ready(&apps[i].c)) continue;
        int ok = published_all();
        for (int k = 0; k < OG_SLOTS; k++) ok &= shown(k, apps[i].seed);
        if (!ok) { if (++wrong_run > ready_wrong) ready_wrong = wrong_run; } else wrong_run = 0;
        any = 1;
    }
    if (!any) wrong_run = 0;
}
static void run(double s) { for (double end = now + s; now < end;) step(); }
static int until(int (*f)(void), double s) { for (double end = now + s; now < end;) { if (f()) return 1; step(); } return f(); }

static int a0_ready(void) { return ows_client_ready(&apps[0].c); }
static int a1_ready(void) { return ows_client_ready(&apps[1].c); }
static int a0_failed(void) { return ows_client_state(&apps[0].c) == OWS_FAILED; }
static int a0_idle(void) { return ows_client_state(&apps[0].c) == OWS_IDLE; }
static int gallery_clean(void) { return !surf_entries() && !og_receipts(&og) && !og.draining && og.stage < 0; }

static void app_up(int i, const char *slug, uint32_t token) {
    struct appx *a = &apps[i];
    ows_client_init(&a->c, app_send, a);
    a->slug = slug; a->token = token; a->reg = 1; a->id = i;
    ows_client_identity(&a->c, slug, token, ows_host_caps(&host), 1, now);
}
static void begin(int i, uint32_t seed) { apps[i].seed = seed; MUST(ows_client_begin(&apps[i].c, draw(seed), now) > 0, "begin"); }

static void setup(int foreign) {
    memset(&S, 0, sizeof S); memset(apps, 0, sizeof apps); memset(&to_host, 0, sizeof to_host); memset(&to_apps, 0, sizeof to_apps);
    S.manager = 0x10000; S.nodes = 1; S.hook = 1; S.decode = 3; S.fail_slot = -1;
    for (int i = 0; i < OG_ENTRIES; i++) sim_reset_entry(i);
    sim_occupy(foreign);
    og_init(&og, &G);
    ows_host_init(&host, og_provider(&og), app_ok, host_reply, NULL);
    ready_wrong = wrong_run = max_posts = 0;
    app_up(0, "store", 0xA11CE);
    app_up(1, "other", 0xB0B);
}
static void after_tol(const char *what, double tolerate) {
    CHECK(!S.overwrite, "%s: a staging written while an entry still used it (%d)", what, S.overwrite);
    CHECK(!S.clear_live, "%s: a receipt cleared while its entry was alive (%d)", what, S.clear_live);
    CHECK(!S.tiles_misuse, "%s: tiles used outside the held snapshot (%d)", what, S.tiles_misuse);
    CHECK(ready_wrong * DT <= tolerate + 1e-9, "%s: READY with something else showing for %.2f s", what, ready_wrong * DT);
    CHECK(max_posts <= 1, "%s: %d gallery requests (posted or tried) in one og_tick", what, max_posts);
}

static void after(const char *what) { after_tol(what, 0); }
#define LOSS_S (OG_REFRESH_S + 2 * OG_PERIOD_S + 0.05)   // a loss under og is reported within this

// ---- scenarios ----
static void t_basic(void) {
    setup(40);
    CHECK(ows_host_caps(&host) & PH_CAP_OWNED, "a host with og offers the cap");
    run(1);
    CHECK(!S.posts, "idle: no gallery requests at all (%d)", S.posts);
    begin(0, 1);
    int seen_partial = 0;
    for (double end = now + 10; now < end && !a0_ready();) {
        step();
        if (og.ready && og.ready != OWS_ALL) seen_partial = 1;
        CHECK(!(ows_client_ready(&apps[0].c) && !published_all()), "app READY before all eight published");
    }
    CHECK(a0_ready(), "eight confirmed, the app is READY (%.2f s)", now);
    CHECK(seen_partial, "the ready bits came in one by one, READY only at all eight");
    CHECK(S.submits_run == 8 && og.submits == 8 && !S.retires_run, "8 submits, no retirement (%d, %d)", S.submits_run, S.retires_run);
    for (int k = 0; k < OG_SLOTS; k++) CHECK(shown(k, 1), "fruitbasket_s%d holds tile %d", k, k);
    int before = S.posts; run(5);
    CHECK(a0_ready() && S.posts - before <= 6, "READY and quiet: %d requests in 5 s (a look every %.1f s)", S.posts - before, OG_REFRESH_S);
    CHECK(S.submits_run == 8, "no resubmits while READY");
    // a new snapshot from the same app: the old eight are retired and gone before the new ones go in
    begin(0, 2);
    CHECK(until(a0_ready, 15), "the next snapshot READY (%.2f s)", now);
    for (int k = 0; k < OG_SLOTS; k++) CHECK(shown(k, 2), "fruitbasket_s%d holds the new tile", k);
    CHECK(S.retires_run == 8 && S.submits_run == 16, "8 retires + 8 submits (%d, %d)", S.retires_run, S.submits_run);
    ows_client_close(&apps[0].c, now);
    CHECK(until(gallery_clean, 10), "closed: all eight retired and gone, nothing held");
    CHECK(a0_idle() && S.retires_run == 16, "app idle, 16 retires (%d)", S.retires_run);
    before = S.posts; run(2);
    CHECK(S.posts == before, "idle again: no requests (%d)", S.posts - before);
    after("basic");
}

static void t_foreground(void) {
    setup(40);
    begin(0, 3);
    CHECK(until(a0_ready, 10), "app 0 READY");
    begin(1, 4); run(1);
#if OWS_HOST_STAGES > 1
    // a host with room for two: og itself says busy (one snapshot at a time)
    CHECK(ows_client_state(&apps[1].c) == OWS_WAITING && host.st[1].state == OWS_S_BUSY, "app 1 waits (og busy) %d %d",
          ows_client_state(&apps[1].c), host.st[1].state);
#else
    // phoned's build (one stage): the host says no stage
    CHECK(ows_client_state(&apps[1].c) == OWS_SENDING && !ows_client_ready(&apps[1].c), "app 1 waits (no stage) %d", ows_client_state(&apps[1].c));
#endif
    CHECK(S.submits_run == 8 && a0_ready(), "app 0 keeps its eight, nothing of app 1 submitted");
    ows_client_close(&apps[0].c, now);
    int first = -1, taken = -1;   // surface entries alive when app 1's first submit ran / when og took app 1's snapshot
    for (double end = now + 15; now < end && !a1_ready();) {
        step();
        if (taken < 0 && og.stage >= 0) taken = surf_entries() + og_receipts(&og);
        if (first < 0 && S.submits_run == 9) first = surf_entries();
    }
    CHECK(taken == 0, "og took app 1's snapshot only once app 0's were all released (%d left)", taken);
    CHECK(a1_ready(), "app 1 READY after app 0's eight were released (%.2f s)", now);
    CHECK(first == 1, "app 1's first submit went in with none of app 0's left (%d alive)", first);
    for (int k = 0; k < OG_SLOTS; k++) CHECK(shown(k, 4), "fruitbasket_s%d shows app 1", k);
    CHECK(S.retires_run == 8 && S.submits_run == 16, "8 retires then 8 submits (%d, %d)", S.retires_run, S.submits_run);
    after("foreground");
}

static int some_posted_some_queued(void) {
    int pending = S.post.op == P_SUBMIT, queued = 0, done = 0;
    for (int i = 0; i < OG_ENTRIES; i++) if (S.e[i].slot >= 0 && S.e[i].state != 10) { queued += S.e[i].state == 2; done += S.e[i].state == 9; }
    return pending && queued && done;
}
static void t_cancel(void) {
    setup(40);
    S.decode = 40;   // 0.4 s to decode each
    begin(0, 5);
    int got = 0;
    for (double end = now + 10; now < end && !got;) {
        step();
        if (some_posted_some_queued()) got = 1;
        if (S.e[0].state == 9) S.decode = 1000;   // (keep the later ones queued)
    }
    S.hook = 0;   // the posted submit stays on the channel for now
    CHECK(got, "mid-load: one submit posted, some queued (state 2), some decoded");
    int posted = og.submits;
    ows_client_close(&apps[0].c, now);
    run(0.3);
    CHECK(og.stage < 0 && og.draining && !og.tiles, "released: draining, the host's tiles let go (held=%d draining=%d)", og.stage, og.draining);
    CHECK(og.submits == posted, "nothing submitted after the release");
    S.hook = 1;
    run(1);
    for (int i = 0; i < OG_ENTRIES; i++) if (S.e[i].slot >= 0 && S.e[i].state == 2) S.e[i].delay = 0;   // (the worker gets to them)
    CHECK(until(gallery_clean, 10), "queued, posted and decoded slots all retired and cleared (%d retires)", S.retires_run);
    CHECK(S.retires_run == S.submits_run, "one retire for each entry the gallery took (%d / %d)", S.retires_run, S.submits_run);
    CHECK(!S.refused9, "a queued entry is retired once decoded, never asked while still working (%d refused)", S.refused9);
    CHECK(a0_idle(), "the app's cancel answered");
    // the next one goes in clean
    S.decode = 3; begin(0, 6);
    CHECK(until(a0_ready, 10), "a new snapshot after the cancel: READY");
    for (int k = 0; k < OG_SLOTS; k++) CHECK(shown(k, 6), "fruitbasket_s%d", k);
    after("cancel");
}

static void t_app_gone(void) {
    setup(40);
    S.decode = 30;
    begin(0, 7); run(0.6);
    CHECK(og.submits > 0 && !a0_ready(), "loading (%d submitted)", og.submits);
    apps[0].reg = 0;   // the app is gone: the host frees its stage, og releases everything
    run(0.1);
    CHECK(og.stage < 0, "released when the app went");
    CHECK(until(gallery_clean, 10), "all of its slots retired and cleared");
    after("app gone");
}

static void t_icons(void) {
    setup(52);   // 12 free
    S.icons_wanted = 8;
    begin(0, 8); run(3);
    CHECK(!S.submits_run && !S.posts_tick, "12 free, 8 for icons: no surface submitted (%d)", S.submits_run);
    CHECK(ows_client_state(&apps[0].c) == OWS_WAITING, "the app waits (fallback shows)");
    S.icons_wanted = 0;   // (the icons are in elsewhere / icons off)
    CHECK(until(a0_ready, 10), "room for all eight: READY");
    // icons short of entries while surfaces hold eight: the surfaces give theirs back
    setup(40); begin(0, 9);
    CHECK(until(a0_ready, 10), "READY with 16 free");
    sim_occupy(52);   // the game took more: 4 free
    S.icons_wanted = 8;
    CHECK(until(a0_failed, 5), "icons need the entries: the snapshot is reported lost");
    CHECK(ows_client_code(&apps[0].c) == OWS_C_LOST && og.yields == 1, "code LOST (%d), one yield", ows_client_code(&apps[0].c));
    CHECK(until(gallery_clean, 10), "its eight retired and freed for the icons");
    int subs = S.submits_run;
    begin(0, 10); run(3);
    CHECK(S.submits_run == subs, "asking again is held back while icons wait");
    after("icons");
}

static void t_manager(void) {
    setup(40);
    begin(0, 11);
    CHECK(until(a0_ready, 10), "READY");
    int retires = S.retires_run;
    sim_rebuild();   // the gallery manager torn down and built again
    CHECK(until(a0_failed, 5), "the new gallery doesn't have them: lost");
    CHECK(ows_client_code(&apps[0].c) == OWS_C_LOST && og.why && !strcmp(og.why, "gallery replaced"), "code LOST, seen as a new gallery (%s)", og.why ? og.why : "-");
    run(0.5);
    CHECK(!og_receipts(&og) && S.retires_run == retires, "receipts cleared without retiring dead entries");
    begin(0, 12);
    CHECK(until(a0_ready, 10), "again on the new gallery: READY");
    for (int k = 0; k < OG_SLOTS; k++) CHECK(shown(k, 12), "fruitbasket_s%d", k);
    after_tol("manager", LOSS_S);
}

static void t_reset(void) {
    setup(40);
    begin(0, 13); run(0.2);
    // a reset with a snapshot request on its way: its late answer must not count
    S.hook = 0; run(0.1);
    uint32_t stale = S.post.op == P_SNAP ? S.post.serial : 0;
    og_reset(&og);
    S.hook = 1; run(0.05);
    CHECK(until(a0_failed, 3), "reset: the held snapshot is reported lost");
    CHECK(!stale || S.snap_serial == stale || og.snap != stale, "the stale answer was never waited on");
    // the game's entries are still there (a reset only belongs where they died): og must not write over them
    int subs = S.submits_run, alive = surf_entries();
    begin(0, 14);
    run(2);
    CHECK(alive > 0 && !S.overwrite && S.submits_run - subs <= OG_SLOTS - alive,
          "%d old entries still alive: none written over, only the %d free slots submitted (%d)", alive, OG_SLOTS - alive, S.submits_run - subs);
    // now they really go (the manager is rebuilt): a retry goes through
    sim_rebuild();
    for (double end = now + 40; now < end && ows_client_state(&apps[0].c) != OWS_FAILED && !a0_ready();) step();
    if (!a0_ready()) begin(0, 15);
    CHECK(until(a0_ready, 10), "after the gallery really emptied: READY");
    after_tol("reset", LOSS_S);
}

static void t_refusals(void) {
    setup(40);
    S.nodes = 0;   // no free tracking node: every submit refused -7
    begin(0, 16); run(1.5);
    CHECK(S.refused7 > 0 && !a0_failed(), "-7: retried, not failed (%d refusals, why %s, code %d)", S.refused7, og.why ? og.why : "-", ows_client_code(&apps[0].c));
    S.nodes = 1;
    CHECK(until(a0_ready, 10), "room again: READY");
    // a retirement refused because the worker is busy: asked again
    S.worker_on_retire = 2;
    ows_client_close(&apps[0].c, now);
    CHECK(until(gallery_clean, 10), "-9 twice, then retired (%d)", S.refused9);
    CHECK(S.refused9 == 2, "two refusals seen");
    // a decode failure: lost, everything released
    S.fail_slot = 3; begin(0, 17);
    CHECK(until(a0_failed, 10), "decode failed: lost");
    CHECK(until(gallery_clean, 10), "the failed entry and the others retired");
    S.fail_slot = -1; begin(0, 18);
    CHECK(until(a0_ready, 10), "then READY");
    after("refusals");
}

static void t_timeout(void) {
    setup(40);
    S.hook = 0;   // the script hook never runs: nothing answered
    begin(0, 19);
    int busy = 0;
    for (double end = now + OG_LOAD_S + 2; now < end && !a0_failed();) { step(); busy |= S.posts > 1; }
    CHECK(a0_failed() && ows_client_code(&apps[0].c) == OWS_C_LOST, "not confirmed in %.0f s: lost", OG_LOAD_S);
    CHECK(!busy, "one request posted and left there, not repeated while the channel is taken (%d)", S.posts);
    S.hook = 1;
    CHECK(until(gallery_clean, 10), "the channel back: whatever went in is released");
    begin(0, 20);
    CHECK(until(a0_ready, 10), "then READY");
    after("timeout");
}

static void t_broken(void) {
    setup(40);
    begin(0, 21);
    CHECK(until(a0_ready, 10), "READY");
    S.broken_commit = 1;
    ows_client_close(&apps[0].c, now);   // (the clear after retirement fails)
    run(2);
    CHECK(og.broken, "a failed receipt write stops og (%s)", og.why ? og.why : "");
    int posts = S.posts; run(1);
    CHECK(S.posts == posts, "no gallery requests once stopped");
    begin(0, 22); run(0.5);
    CHECK(a0_failed() && ows_client_code(&apps[0].c) == OWS_C_REFUSED, "new snapshots refused while stopped (%d)", ows_client_code(&apps[0].c));
    S.broken_commit = 0;
    sim_rebuild(); og_reset(&og);   // (the game's gallery gone and back: phoned resets)
    begin(0, 23);
    CHECK(until(a0_ready, 10), "after og_reset: READY");
    after("broken");
}

static void t_stale(void) {
    setup(40);
    begin(0, 24);
    CHECK(until(a0_ready, 10), "READY");
    S.old = S.snapv;   // an answer showing the first snapshot's eight, published
    ows_client_close(&apps[0].c, now);
    CHECK(until(gallery_clean, 10), "released");
    S.decode = 50; begin(0, 25);
    int base = og.submits;
    for (double end = now + 5; now < end && og.submits - base < 3;) step();
    CHECK(og.submits - base >= 3 && !og.ready, "loading the second one (%d submitted)", og.submits - base);
    while (!og.snap) step();
    S.replay = 1;   // the answer og waits for comes back as the old one
    while (S.replay) step();
    CHECK(!og.broken && !og.ready, "an old answer is not used (ready %02x, %s)", og.ready, og.why ? og.why : "-");
    S.decode = 3;
    CHECK(until(a0_ready, 15), "READY on the real answers");
    for (int k = 0; k < OG_SLOTS; k++) CHECK(shown(k, 25), "fruitbasket_s%d", k);
    after("stale");
}

int main(void) {
    t_basic(); t_stale(); t_foreground(); t_cancel(); t_app_gone(); t_icons(); t_manager(); t_reset(); t_refusals(); t_timeout(); t_broken();
    if (fails) { fprintf(stderr, "owned_gallery: %d of %d checks failed\n", fails, checks); return 1; }
    printf("owned_gallery: %d checks ok\n", checks);
    return 0;
}
