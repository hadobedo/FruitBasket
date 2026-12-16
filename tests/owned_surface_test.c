// owned_surface_test.c - owned_surface_client.h -> owned_surface_host.h end to end, two processes over real UDP on
// 127.0.0.1. Each scenario forks a host process (ows_host + a test provider that checks every byte of all eight
// tiles against the pattern the app drew) and drives one or more apps from this one, through a send shim that can
// drop, repeat, hold back and reorder datagrams. A test-only control message (type 200) registers apps on the host,
// steers the provider and asks for a report (201).
// Built and run by tests/owned_surface_test.py.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "owned_surface_client.h"
#include "owned_surface_host.h"

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void nap(void) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s: ", __func__, __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

// ---- the snapshot pattern: tile t of seed s; the first 8 bytes say which ----
static uint64_t xs(uint64_t *x) { *x ^= *x << 13; *x ^= *x >> 7; *x ^= *x << 17; return *x; }
static void draw_tile(uint8_t *p, uint32_t seed, int t) {
    uint64_t x = 0x9E3779B97F4A7C15ull * (seed * 8u + (unsigned)t + 1);
    for (size_t i = 0; i < OWS_TILE_BYTES; i += 8) { uint64_t v = xs(&x); memcpy(p + i, &v, 8); }
    uint64_t id = (uint64_t)seed << 8 | (unsigned)t; memcpy(p, &id, 8);
}
static void draw(uint8_t *snap, uint32_t seed) { for (int t = 0; t < OWS_TILES; t++) draw_tile(snap + (size_t)t * OWS_TILE_BYTES, seed, t); }

// ---- control messages (test only) ----
enum { CTL = 200, REPORT = 201 };
enum { C_REG = 1, C_UNREG, C_BUSY, C_HOLD, C_CONFIRM, C_REFUSE, C_LOSE, C_DEAF, C_NOPROVIDER, C_REPORT, C_QUIT };
struct ctl { struct ph_hdr h; uint32_t op; int32_t arg; };   // h.slug / h.token: the app for REG / UNREG
struct report {
    struct ph_hdr h;
    uint32_t caps; int hash_bad; int submits, busy_answers, releases, tiles_ok, tiles_bad, last_seed, polls_ready;
    int stage_used[OWS_HOST_STAGES], stage_state[OWS_HOST_STAGES]; uint32_t stage_gen[OWS_HOST_STAGES];
    char stage_slug[OWS_HOST_STAGES][24];
};

// ---- host process ----
#define NREG 8
static struct { char slug[24]; uint32_t token; int used; } reg[NREG];
static struct tp {   // the test provider
    int busy_left, hold, refuse, lose;
    int submits, busy_answers, releases, tiles_ok, tiles_bad, last_seed, polls_ready;
    struct { int held; uint32_t gen; const uint8_t *tiles; } s[OWS_HOST_STAGES];
} tp;
static int tp_submit(void *ctx, int st, const char *slug, uint32_t gen, const uint8_t *tiles) {
    (void)ctx; (void)slug;
    if (tp.refuse) return -1;
    if (tp.busy_left > 0) { tp.busy_left--; tp.busy_answers++; return OWS_P_BUSY; }
    if (tp.s[st].held) { fprintf(stderr, "host: submit on a held stage %d\n", st); tp.tiles_bad += 100; }
    static uint8_t want[OWS_TILE_BYTES];
    uint64_t id; memcpy(&id, tiles, 8);
    uint32_t seed = (uint32_t)(id >> 8);
    for (int t = 0; t < OWS_TILES; t++) {   // every byte of every tile, as the app drew it
        draw_tile(want, seed, t);
        if (memcmp(want, tiles + (size_t)t * OWS_TILE_BYTES, OWS_TILE_BYTES)) tp.tiles_bad++; else tp.tiles_ok++;
    }
    tp.last_seed = (int)seed; tp.submits++;
    tp.s[st].held = 1; tp.s[st].gen = gen; tp.s[st].tiles = tiles;
    return OWS_P_OK;
}
static int tp_poll(void *ctx, int st, uint32_t gen) {
    (void)ctx;
    if (!tp.s[st].held || tp.s[st].gen != gen) { tp.tiles_bad += 1000; return -1; }   // (asked about something it doesn't hold)
    if (tp.lose) return -1;
    if (tp.hold) return 0x0F;   // half confirmed: not ready
    tp.polls_ready++;
    return OWS_ALL;
}
static void tp_release(void *ctx, int st, uint32_t gen) {
    (void)ctx;
    if (!tp.s[st].held || tp.s[st].gen != gen) { fprintf(stderr, "host: release of what it doesn't hold\n"); tp.tiles_bad += 1000; }
    tp.s[st].held = 0; tp.s[st].tiles = NULL; tp.releases++;
}
static const struct ows_provider provider = { tp_submit, tp_poll, tp_release, NULL };
static int host_sock;
static int app_ok(void *ctx, const char *slug, uint32_t token) {
    (void)ctx;
    for (int i = 0; i < NREG; i++) if (reg[i].used && reg[i].token == token && !strcmp(reg[i].slug, slug)) return 1;
    return 0;
}
static void host_reply(void *ctx, const struct sockaddr_in *to, const void *msg, size_t n) {
    (void)ctx; sendto(host_sock, msg, n, 0, (const struct sockaddr *)to, sizeof *to);
}
static struct ows_host H;
static void host_main(int sock) {
    host_sock = sock;
    ows_host_init(&H, &provider, app_ok, host_reply, NULL);
    int deaf = 0;
    union { struct ph_hdr h; struct ctl c; uint8_t b[sizeof(struct ph_pic) + 64]; } m;   // (phoned's receive buffer)
    double end = now_s() + 60;
    while (now_s() < end) {
        for (int guard = 0; guard < 64; guard++) {   // (as net_poll: 64 datagrams a pass)
            struct sockaddr_in from; socklen_t fl = sizeof from;
            ssize_t n = recvfrom(sock, &m, sizeof m, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
            if (n < (ssize_t)sizeof(struct ph_hdr)) break;
            m.h.slug[sizeof m.h.slug - 1] = 0;
            if (m.h.type == CTL) {
                struct ctl *c = &m.c;
                if (c->op == C_REG) for (int i = 0; i < NREG; i++) {
                    if (reg[i].used && !strcmp(reg[i].slug, c->h.slug)) { reg[i].token = c->h.token; break; }
                    if (!reg[i].used) { reg[i].used = 1; strcpy(reg[i].slug, c->h.slug); reg[i].token = c->h.token; break; }
                }
                if (c->op == C_UNREG) for (int i = 0; i < NREG; i++)
                    if (reg[i].used && !strcmp(reg[i].slug, c->h.slug)) { reg[i].used = 0; ows_host_app_gone(&H, c->h.slug); }
                if (c->op == C_BUSY) tp.busy_left = c->arg;
                if (c->op == C_HOLD) tp.hold = 1;
                if (c->op == C_CONFIRM) tp.hold = 0;
                if (c->op == C_REFUSE) tp.refuse = c->arg;
                if (c->op == C_LOSE) tp.lose = c->arg;
                if (c->op == C_DEAF) deaf = 1;
                if (c->op == C_NOPROVIDER) ows_host_init(&H, NULL, app_ok, host_reply, NULL);
                if (c->op == C_QUIT) _exit(0);
                if (c->op == C_REPORT) {
                    struct report r; memset(&r, 0, sizeof r); r.h.type = REPORT; r.h.ver = PH_VER;
                    r.caps = ows_host_caps(&H); for (int i = 0; i < OWS_HOST_STAGES; i++) r.hash_bad += H.st[i].hash_bad; r.submits = tp.submits; r.busy_answers = tp.busy_answers;
                    r.releases = tp.releases; r.tiles_ok = tp.tiles_ok; r.tiles_bad = tp.tiles_bad;
                    r.last_seed = tp.last_seed; r.polls_ready = tp.polls_ready;
                    for (int i = 0; i < OWS_HOST_STAGES; i++) {
                        r.stage_used[i] = H.st[i].used; r.stage_state[i] = H.st[i].state; r.stage_gen[i] = H.st[i].gen;
                        memcpy(r.stage_slug[i], H.st[i].slug, 24);
                    }
                    sendto(sock, &r, sizeof r, 0, (struct sockaddr *)&from, fl);
                }
                continue;
            }
            if (deaf) continue;   // (an older phoned: no PH_OWN_* handling, it drops them)
            ows_host_receive(&H, &m, (size_t)n, &from, now_s());
        }
        if (!deaf) ows_host_tick(&H, now_s());
        nap();
    }
    _exit(3);
}

// ---- the app side: a client per app, each on its own socket, through a shim ----
#define HELD_MAX 160
struct shim {
    int sock; struct sockaddr_in host;
    int drop_every, drop_begins, dup, reorder, hold_all;   // hold_all: keep chunks back until released by hand
    int sent, chunks, chunks_tick, max_chunks_tick, begins, cancels, nchunk_seen;
    int nheld; struct { size_t n; uint8_t b[sizeof(struct ph_own_chunk)]; } held[HELD_MAX];
};
static int shim_raw(struct shim *s, const void *m, size_t n) {
    ssize_t r = sendto(s->sock, m, n, MSG_DONTWAIT, (struct sockaddr *)&s->host, sizeof s->host);
    if (r < 0) return -1;
    s->sent++; return 0;
}
static int shim_send(void *ctx, const void *m, size_t n) {
    struct shim *s = ctx; const struct ph_hdr *h = m;
    if (h->type == PH_OWN_BEGIN) { s->begins++; if (s->drop_begins > 0) { s->drop_begins--; return 0; } }
    if (h->type == PH_OWN_CANCEL) s->cancels++;
    if (h->type != PH_OWN_CHUNK) return shim_raw(s, m, n);
    s->chunks++; s->chunks_tick++;
    if (s->chunks_tick > s->max_chunks_tick) s->max_chunks_tick = s->chunks_tick;
    s->nchunk_seen++;
    if (s->drop_every && s->nchunk_seen % s->drop_every == 0) return 0;   // (lost on the way)
    if ((s->reorder || s->hold_all) && s->nheld < HELD_MAX) {
        s->held[s->nheld].n = n; memcpy(s->held[s->nheld].b, m, n); s->nheld++;
        return 0;
    }
    if (s->hold_all) return 0;   // (held back and no room: lost)
    if (shim_raw(s, m, n)) return -1;
    if (s->dup) shim_raw(s, m, n);
    return 0;
}
static void shim_release(struct shim *s, int reverse) {   // the held ones, now (reversed, or every other one first)
    if (reverse) for (int i = s->nheld - 1; i >= 0; i--) shim_raw(s, s->held[i].b, s->held[i].n);
    else { for (int i = 1; i < s->nheld; i += 2) shim_raw(s, s->held[i].b, s->held[i].n);
           for (int i = 0; i < s->nheld; i += 2) shim_raw(s, s->held[i].b, s->held[i].n); }
    s->nheld = 0;
}

struct app { const char *slug; uint32_t token; struct shim sh; struct ows_client c; uint8_t last_status[sizeof(struct ph_own_status)]; int statuses, readys; };
static uint16_t host_port; static int ctl_sock; static pid_t host_pid;

static int udp(void) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a)) { perror("udp"); exit(2); }
    return s;
}
static struct sockaddr_in host_addr(void) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(host_port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    return a;
}
static void host_start(void) {
    int hs = udp();
    struct sockaddr_in a; socklen_t l = sizeof a; getsockname(hs, (struct sockaddr *)&a, &l);
    host_port = ntohs(a.sin_port);
    host_pid = fork();
    if (!host_pid) host_main(hs);
    close(hs);
    ctl_sock = udp();
    struct timeval tv = {1, 0}; setsockopt(ctl_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}
static void ctl(int op, int32_t arg, const char *slug, uint32_t token) {
    struct ctl c; memset(&c, 0, sizeof c); ows_hdr(&c.h, CTL, sizeof c, slug, token); c.op = (uint32_t)op; c.arg = arg;
    struct sockaddr_in h = host_addr();
    sendto(ctl_sock, &c, sizeof c, 0, (struct sockaddr *)&h, sizeof h);
}
static struct report report(void) {
    ctl(C_REPORT, 0, "", 0);
    struct report r; memset(&r, 0, sizeof r);
    if (recv(ctl_sock, &r, sizeof r, 0) != (ssize_t)sizeof r || r.h.type != REPORT) { fprintf(stderr, "no report\n"); exit(2); }
    return r;
}
static void host_stop(void) {
    ctl(C_QUIT, 0, "", 0);
    int st; waitpid(host_pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st)) { fails++; fprintf(stderr, "FAIL host process exit %d\n", st); }
    close(ctl_sock);
}
static void app_open(struct app *a, const char *slug, uint32_t token, uint32_t caps) {
    memset(a, 0, sizeof *a);
    a->slug = slug; a->token = token;
    a->sh.sock = udp(); a->sh.host = host_addr();
    ows_client_init(&a->c, shim_send, &a->sh);
    ctl(C_REG, 0, slug, token);
    ows_client_identity(&a->c, slug, token, caps, 1, now_s());
}
static void app_close_sock(struct app *a) { close(a->sh.sock); }
static void pump(struct app **as, int n) {   // one app loop pass for each: receive, tick
    for (int k = 0; k < n; k++) {
        struct app *a = as[k];
        uint8_t b[sizeof(struct ph_pic) + 64];
        ssize_t r;
        while ((r = recv(a->sh.sock, b, sizeof b, MSG_DONTWAIT)) > 0) {
            if (r == sizeof(struct ph_own_status) && ((struct ph_hdr *)b)->type == PH_OWN_STATUS) {
                memcpy(a->last_status, b, sizeof a->last_status); a->statuses++;
                if (((struct ph_own_status *)b)->state == OWS_S_READY) a->readys++;   // (any READY the host ever said)
            }
            ows_client_receive(&a->c, b, (size_t)r, now_s());
        }
        a->sh.chunks_tick = 0;
        ows_client_tick(&a->c, now_s());
    }
}
// Run the apps until cond (or the time is up): 1 if cond came true.
#define RUN_UNTIL(as, n, secs, cond) ({ double _end = now_s() + (secs); int _ok = 0; \
    while (now_s() < _end) { pump(as, n); if (cond) { _ok = 1; break; } nap(); } _ok; })
static void run_for(struct app **as, int n, double secs) { double end = now_s() + secs; while (now_s() < end) { pump(as, n); nap(); } }

static uint8_t snap[OWS_BYTES];

// ---- scenarios ----
static void t_all_eight(void) {   // every tile arrives; not ready until the provider confirms
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "ownapp", 0x1111, PH_CAP_EXT | PH_CAP_OWNED);
    ctl(C_HOLD, 0, "", 0);
    draw(snap, 7);
    int64_t gen = ows_client_begin(&a.c, snap, now_s());
    CHECK(gen > 0, "begin %lld", (long long)gen);
    int got = RUN_UNTIL(as, 1, 3, ows_client_state(&a.c) == OWS_WAITING);
    CHECK(got, "state %d", ows_client_state(&a.c));
    run_for(as, 1, 0.2);
    struct report r = report();
    CHECK(r.submits == 1 && r.tiles_ok == 8 && r.tiles_bad == 0 && r.last_seed == 7, "submits %d ok %d bad %d seed %d", r.submits, r.tiles_ok, r.tiles_bad, r.last_seed);
    CHECK(r.stage_state[0] == OWS_S_PROVIDING, "host state %d (bytes all in, not confirmed)", r.stage_state[0]);
    CHECK(!ows_client_ready(&a.c) && ows_client_ready_mask(&a.c) == 0 && a.readys == 0, "ready before confirmation (%d READY)", a.readys);
    CHECK(r.caps == PH_CAP_OWNED, "caps %#x", r.caps);
    CHECK(a.sh.max_chunks_tick <= OWS_BURST && a.sh.chunks == OWS_CHUNKS, "burst %d chunks %d", a.sh.max_chunks_tick, a.sh.chunks);
    ctl(C_CONFIRM, 0, "", 0);
    got = RUN_UNTIL(as, 1, 2, ows_client_ready(&a.c));
    CHECK(got && ows_client_ready_mask(&a.c) == OWS_ALL, "ready after confirmation (state %d)", ows_client_state(&a.c));
    run_for(as, 1, 1.5);   // keepalives: it stays ready
    CHECK(ows_client_ready(&a.c), "still ready across keepalives");
    ows_client_close(&a.c, now_s());
    CHECK(!ows_client_ready(&a.c), "ready drops at close");
    got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_IDLE);
    r = report();
    CHECK(got && r.releases == 1 && !r.stage_used[0], "closed: state %d releases %d used %d", ows_client_state(&a.c), r.releases, r.stage_used[0]);
    app_close_sock(&a); host_stop();
}

static void t_drop_reorder_dup(void) {
    for (int mode = 0; mode < 4; mode++) {
        host_start();
        static struct app a; struct app *as[] = {&a};
        app_open(&a, "lossy", 0x2222 + mode, PH_CAP_OWNED);
        if (mode == 0) { a.sh.drop_every = 3; a.sh.drop_begins = 2; }   // every third chunk lost, the first BEGINs too
        if (mode == 1) a.sh.reorder = 1;
        if (mode == 2) a.sh.dup = 1;
        if (mode == 3) { a.sh.drop_every = 5; a.sh.reorder = 1; a.sh.dup = 1; }
        draw(snap, 100 + mode);
        ows_client_begin(&a.c, snap, now_s());
        double end = now_s() + 4; int flip = 0;
        while (now_s() < end && !ows_client_ready(&a.c)) {
            pump(as, 1);
            if (a.sh.reorder && a.sh.nheld && (++flip % 3 == 0)) shim_release(&a.sh, flip % 2);
            nap();
        }
        struct report r = report();
        CHECK(ows_client_ready(&a.c), "mode %d: state %d code %d", mode, ows_client_state(&a.c), ows_client_code(&a.c));
        CHECK(r.submits == 1 && r.tiles_ok == 8 && r.tiles_bad == 0 && r.last_seed == 100 + mode,
              "mode %d: submits %d ok %d bad %d seed %d", mode, r.submits, r.tiles_ok, r.tiles_bad, r.last_seed);
        CHECK(a.sh.max_chunks_tick <= OWS_BURST, "mode %d burst %d", mode, a.sh.max_chunks_tick);
        if (mode == 0) CHECK(a.sh.chunks > OWS_CHUNKS, "lost chunks sent again (%d)", a.sh.chunks);
        app_close_sock(&a); host_stop();
    }
}

static void t_retry_replay(void) {   // a whole older snapshot replayed late under the old gen: ignored
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "replay", 0x3333, PH_CAP_OWNED);
    a.sh.hold_all = 1;   // gen 1's chunks never reach the host on time
    draw(snap, 1);
    ows_client_begin(&a.c, snap, now_s());
    run_for(as, 1, 0.3);
    int old = a.sh.nheld;
    CHECK(old >= OWS_CHUNKS, "held %d", old);
    static struct shim keep; keep = a.sh; keep.hold_all = 0;   // (gen 1's chunks, to replay)
    a.sh.hold_all = 0; a.sh.nheld = 0;
    draw(snap, 2);
    int64_t g2 = ows_client_begin(&a.c, snap, now_s());   // the retry: a new gen, new bytes
    CHECK(g2 == 2, "gen %lld", (long long)g2);
    shim_release(&keep, 1);   // gen 1, late, while gen 2 comes in (right after its BEGIN)
    int got = RUN_UNTIL(as, 1, 3, ows_client_ready(&a.c));
    struct report r = report();
    CHECK(got && r.submits == 1 && r.last_seed == 2 && r.tiles_ok == 8 && !r.tiles_bad && !r.hash_bad, "ready %d submits %d seed %d ok %d bad %d hash %d", got, r.submits, r.last_seed, r.tiles_ok, r.tiles_bad, r.hash_bad);
    // the same gen again (a duplicate BEGIN): only a status, nothing re-submitted
    ows_client_send_begin(&a.c, now_s()); ows_client_send_begin(&a.c, now_s());
    run_for(as, 1, 0.2);
    r = report();
    CHECK(r.submits == 1 && ows_client_ready(&a.c), "duplicate begin re-submitted (%d)", r.submits);
    app_close_sock(&a); host_stop();
}

static void t_busy(void) {
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "busyapp", 0x4444, PH_CAP_OWNED);
    ctl(C_BUSY, 6, "", 0);
    draw(snap, 9);
    ows_client_begin(&a.c, snap, now_s());
    int got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_WAITING);
    CHECK(got && !ows_client_ready(&a.c) && a.readys == 0, "busy: waiting, not ready (%d)", ows_client_state(&a.c));
    got = RUN_UNTIL(as, 1, 3, ows_client_ready(&a.c));
    struct report r = report();
    CHECK(got && r.busy_answers == 6 && r.submits == 1 && r.tiles_ok == 8, "busy then ready: %d busy %d submits %d", got, r.busy_answers, r.submits);
    app_close_sock(&a); host_stop();

    // no free stage: two apps hold both, a third waits (BUSY), and goes once one closes
    host_start();
    static struct app x, y, z; struct app *all[] = {&x, &y, &z};
    app_open(&x, "appx", 1, PH_CAP_OWNED); app_open(&y, "appy", 2, PH_CAP_OWNED); app_open(&z, "appz", 3, PH_CAP_OWNED);
    draw(snap, 11); ows_client_begin(&x.c, snap, now_s());
    draw(snap, 12); ows_client_begin(&y.c, snap, now_s());
    got = RUN_UNTIL(all, 2, 3, ows_client_ready(&x.c) && ows_client_ready(&y.c));
    CHECK(got, "two ready");
    draw(snap, 13); ows_client_begin(&z.c, snap, now_s());
    run_for(all, 3, 0.5);
    r = report();
    CHECK(!ows_client_ready(&z.c) && ows_client_state(&z.c) == OWS_SENDING && z.sh.chunks == 0 && z.c.host_state == OWS_S_BUSY,
          "third: state %d chunks %d host %d", ows_client_state(&z.c), z.sh.chunks, z.c.host_state);
    ows_client_close(&x.c, now_s());
    got = RUN_UNTIL(all, 3, 3, ows_client_ready(&z.c));
    r = report();
    CHECK(got && r.last_seed == 13 && r.tiles_bad == 0 && ows_client_ready(&y.c), "third ready after a close (%d)", got);
    app_close_sock(&x); app_close_sock(&y); app_close_sock(&z); host_stop();
}

static void t_close_in_flight(void) {
    // closed mid-send: late chunks change nothing, the provider never sees it
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "closer", 0x5555, PH_CAP_OWNED);
    a.sh.hold_all = 1;   // (chunks held back: some arrive before the cancel, some after)
    draw(snap, 20);
    ows_client_begin(&a.c, snap, now_s());
    for (int i = 0; i < 4; i++) { pump(as, 1); nap(); }
    CHECK(a.sh.nheld > 0 && a.sh.nheld < OWS_CHUNKS, "held %d", a.sh.nheld);
    shim_release(&a.sh, 0);
    for (int i = 0; i < 2; i++) { pump(as, 1); nap(); }
    ows_client_close(&a.c, now_s());
    run_for(as, 1, 0.05);
    shim_release(&a.sh, 1);
    int got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_IDLE);
    run_for(as, 1, 0.3);
    struct report r = report();
    CHECK(got && r.submits == 0 && !r.stage_used[0] && !r.stage_used[1], "cancel mid-send: state %d submits %d", ows_client_state(&a.c), r.submits);
    app_close_sock(&a); host_stop();

    // closed while the provider has it (unconfirmed); its confirmation then must not show as ready
    host_start();
    app_open(&a, "closer", 0x5556, PH_CAP_OWNED);
    ctl(C_HOLD, 0, "", 0);
    draw(snap, 21);
    ows_client_begin(&a.c, snap, now_s());
    got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_WAITING);
    CHECK(got, "waiting");
    // its cancel is lost the first few times
    struct sockaddr_in nowhere = a.sh.host; nowhere.sin_port = htons(1);
    a.sh.host = nowhere;
    ows_client_close(&a.c, now_s());
    run_for(as, 1, 0.15);
    a.sh.host = host_addr();
    ctl(C_CONFIRM, 0, "", 0);
    got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_IDLE);
    run_for(as, 1, 0.2);
    r = report();
    CHECK(got && !ows_client_ready(&a.c) && r.releases == 1 && r.submits == 1 && !r.stage_used[0], "cancel while providing: state %d releases %d", ows_client_state(&a.c), r.releases);
    CHECK(a.sh.cancels >= 2, "cancel repeated (%d)", a.sh.cancels);
    app_close_sock(&a); host_stop();

    // the app goes away without a word: the host drops its stage after OWS_HOST_IDLE_S
    host_start();
    app_open(&a, "vanish", 0x5557, PH_CAP_OWNED);
    draw(snap, 22);
    ows_client_begin(&a.c, snap, now_s());
    got = RUN_UNTIL(as, 1, 2, ows_client_ready(&a.c));
    CHECK(got, "ready");
    double t0 = now_s();
    while (now_s() - t0 < OWS_HOST_IDLE_S + 0.5 && report().stage_used[0]) { struct timespec ts = {0, 50000000}; nanosleep(&ts, NULL); }
    r = report();
    CHECK(!r.stage_used[0] && r.releases == 1, "silent app dropped (%d, %d)", r.stage_used[0], r.releases);
    app_close_sock(&a); host_stop();
}

static void t_stale_ready(void) {
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "stale", 0x6666, PH_CAP_OWNED);
    draw(snap, 30);
    ows_client_begin(&a.c, snap, now_s());
    int got = RUN_UNTIL(as, 1, 2, ows_client_ready(&a.c));
    CHECK(got, "gen 1 ready");
    uint8_t old_ready[sizeof(struct ph_own_status)]; memcpy(old_ready, a.last_status, sizeof old_ready);
    CHECK(((struct ph_own_status *)old_ready)->state == OWS_S_READY, "captured a READY");
    ctl(C_HOLD, 0, "", 0);
    draw(snap, 31);
    ows_client_begin(&a.c, snap, now_s());
    got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_WAITING);
    // gen 1's READY again (late, or replayed): ignored
    ows_client_receive(&a.c, old_ready, sizeof old_ready, now_s());
    CHECK(got && !ows_client_ready(&a.c), "stale gen READY taken: %d", ows_client_state(&a.c));
    // a READY for the right gen with an old seq: ignored
    struct ph_own_status fake; memcpy(&fake, old_ready, sizeof fake); fake.gen = ows_client_gen(&a.c); fake.seq = 1;
    ows_client_receive(&a.c, &fake, sizeof fake, now_s());
    CHECK(!ows_client_ready(&a.c), "old-seq READY taken");
    // another run's (token) READY: ignored
    fake.seq = 0x7fffffff; fake.h.token ^= 1;
    ows_client_receive(&a.c, &fake, sizeof fake, now_s());
    CHECK(!ows_client_ready(&a.c), "another token's READY taken");
    struct report r = report();
    CHECK(r.releases == 1 && r.submits == 2 && r.last_seed == 31 && r.tiles_bad == 0, "gen 1 released at gen 2 (%d, %d)", r.releases, r.submits);
    // closed, then the provider confirms and an answer for gen 2 comes late: still not ready
    ows_client_close(&a.c, now_s());
    fake.h.token ^= 1; fake.seq = 0x7ffffff0; fake.state = OWS_S_READY; fake.ready = OWS_ALL;
    ows_client_receive(&a.c, &fake, sizeof fake, now_s());
    CHECK(!ows_client_ready(&a.c), "READY after close taken");
    RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_IDLE);
    ows_client_receive(&a.c, &fake, sizeof fake, now_s());
    CHECK(!ows_client_ready(&a.c) && ows_client_state(&a.c) == OWS_IDLE, "READY after idle taken");
    app_close_sock(&a); host_stop();
}

static void t_switched_app(void) {
    host_start();
    static struct app a, b; struct app *as[] = {&a, &b};
    app_open(&a, "first", 0x7777, PH_CAP_OWNED);
    draw(snap, 40);
    ows_client_begin(&a.c, snap, now_s());
    int got = RUN_UNTIL(as, 1, 2, ows_client_ready(&a.c));
    CHECK(got, "first ready");
    // the host replaces it (its slot goes to another app): the stage goes, the first app hears NOAPP at its keepalive
    ctl(C_UNREG, 0, "first", 0);
    app_open(&b, "second", 0x8888, PH_CAP_OWNED);
    got = RUN_UNTIL(as, 2, 3, ows_client_state(&a.c) == OWS_FAILED);
    struct report r = report();
    CHECK(got && !ows_client_ready(&a.c) && ows_client_code(&a.c) == OWS_C_NOHOST && r.releases == 1 && !r.stage_used[0],
          "first after switch: state %d code %d releases %d", ows_client_state(&a.c), ows_client_code(&a.c), r.releases);
    draw(snap, 41);
    ows_client_begin(&b.c, snap, now_s());
    got = RUN_UNTIL(as, 2, 2, ows_client_ready(&b.c));
    r = report();
    CHECK(got && r.last_seed == 41, "second ready");
    // the first app runs again (a new token): its snapshot goes out again by itself
    ctl(C_REG, 0, "first", 0x7778);
    ows_client_identity(&a.c, "first", 0x7778, PH_CAP_OWNED, 1, now_s());   // (its client after the new ack)
    got = RUN_UNTIL(as, 2, 2, ows_client_ready(&a.c));
    r = report();
    CHECK(got && r.last_seed == 40 && r.tiles_bad == 0 && ows_client_ready(&b.c), "first again: %d", got);
    // a re-registration with the old run's snapshot still on the host: the old stage is replaced
    ctl(C_REG, 0, "second", 0x8889);
    ows_client_identity(&b.c, "second", 0x8889, PH_CAP_OWNED, 1, now_s());
    got = RUN_UNTIL(as, 2, 2, ows_client_ready(&b.c));
    r = report();
    int used = r.stage_used[0] + r.stage_used[1];
    CHECK(got && used == 2 && r.tiles_bad == 0, "second's new run: %d used %d", got, used);
    // the host re-registers "first" under a token its client hasn't heard of (no app_gone): the host's own tick drops
    // the stage at once, without waiting for the app or the idle timeout
    int rel = r.releases;
    ctl(C_REG, 0, "first", 0x7779);
    double t0 = now_s(); struct timespec ts = {0, 20000000};
    while (now_s() - t0 < 0.5 && report().releases == rel) nanosleep(&ts, NULL);
    r = report();
    int kept = 0; for (int i = 0; i < OWS_HOST_STAGES; i++) kept += r.stage_used[i] && !strcmp(r.stage_slug[i], "first");
    CHECK(r.releases == rel + 1 && !kept,
          "stale registration's stage kept (%d -> %d)", rel, r.releases);
    app_close_sock(&a); app_close_sock(&b); host_stop();
}

static void t_old_hosts(void) {
    // a host without PH_CAP_OWNED: nothing is ever sent
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "oldhost", 0x9999, PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_COMMIT | PH_CAP_NATIVE | PH_CAP_TOAST);
    draw(snap, 50);
    int64_t r0 = ows_client_begin(&a.c, snap, now_s());
    run_for(as, 1, 0.2);
    ows_client_close(&a.c, now_s());
    run_for(as, 1, 0.1);
    CHECK(r0 == OWS_E_OLDHOST && a.sh.sent == 0 && ows_client_state(&a.c) == OWS_IDLE, "old host: %lld, sent %d", (long long)r0, a.sh.sent);
    // not registered yet
    struct ows_client un; ows_client_init(&un, shim_send, &a.sh);
    CHECK(ows_client_begin(&un, snap, now_s()) == OWS_E_NOAPP && a.sh.sent == 0, "unregistered sent");
    // a host with no provider: no cap bit (so a correct client never sends); a BEGIN anyway fails, never ready
    ctl(C_NOPROVIDER, 0, "", 0);
    struct report r = report();
    CHECK(r.caps == 0, "no provider, caps %#x", r.caps);
    ows_client_identity(&a.c, "oldhost", 0x9999, PH_CAP_OWNED, 1, now_s());   // (lying caps)
    ows_client_begin(&a.c, snap, now_s());
    int got = RUN_UNTIL(as, 1, 1, ows_client_state(&a.c) == OWS_FAILED);
    CHECK(got && !ows_client_ready(&a.c) && ows_client_code(&a.c) == OWS_C_REFUSED, "no provider: state %d code %d", ows_client_state(&a.c), ows_client_code(&a.c));
    // the cap goes away mid-send (a host downgrade): it stops
    ows_client_begin(&a.c, snap, now_s());
    ows_client_identity(&a.c, "oldhost", 0x9999, PH_CAP_EXT, 1, now_s());
    int sent = a.sh.sent; run_for(as, 1, 0.2);
    CHECK(ows_client_state(&a.c) == OWS_FAILED && a.sh.sent == sent, "cap lost: still sending");
    app_close_sock(&a); host_stop();

    // a phoned that drops PH_OWN_* (older than this): never ready, gives up after OWS_SILENT_S
    host_start();
    app_open(&a, "deafhost", 0xAAAA, PH_CAP_OWNED);
    ctl(C_DEAF, 0, "", 0);
    ows_client_begin(&a.c, snap, now_s());
    double t0 = now_s();
    got = RUN_UNTIL(as, 1, OWS_SILENT_S + 1, ows_client_state(&a.c) == OWS_FAILED);
    CHECK(got && !ows_client_ready(&a.c) && ows_client_code(&a.c) == OWS_C_NOHOST && a.sh.chunks == 0, "deaf host: %d code %d chunks %d", got, ows_client_code(&a.c), a.sh.chunks);
    CHECK(now_s() - t0 >= OWS_SILENT_S - 0.1, "gave up early");
    CHECK(a.sh.begins < (OWS_SILENT_S / OWS_POLL_S) + 5, "polls bounded (%d)", a.sh.begins);
    app_close_sock(&a); host_stop();
}

static void t_refused_lost(void) {
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "refuse", 0xBBBB, PH_CAP_OWNED);
    ctl(C_REFUSE, 1, "", 0);
    draw(snap, 60);
    ows_client_begin(&a.c, snap, now_s());
    int got = RUN_UNTIL(as, 1, 2, ows_client_state(&a.c) == OWS_FAILED);
    CHECK(got && ows_client_code(&a.c) == OWS_C_REFUSED, "refused: %d %d", ows_client_state(&a.c), ows_client_code(&a.c));
    ctl(C_REFUSE, 0, "", 0);
    ows_client_begin(&a.c, snap, now_s());
    got = RUN_UNTIL(as, 1, 2, ows_client_ready(&a.c));
    CHECK(got, "ready after refusal");
    ctl(C_LOSE, 1, "", 0);   // the provider loses it (e.g. the game freed the dictionary)
    got = RUN_UNTIL(as, 1, OWS_KEEP_S + 1, ows_client_state(&a.c) == OWS_FAILED);
    struct report r = report();
    CHECK(got && ows_client_code(&a.c) == OWS_C_LOST && !ows_client_ready(&a.c) && r.releases == 1, "lost: %d code %d rel %d", ows_client_state(&a.c), ows_client_code(&a.c), r.releases);
    app_close_sock(&a); host_stop();
}

static void t_bad_messages(void) {   // short, malformed and foreign datagrams: ignored, nothing breaks
    host_start();
    static struct app a; struct app *as[] = {&a};
    app_open(&a, "badmsg", 0xCCCC, PH_CAP_OWNED);
    struct ph_own_chunk c; memset(&c, 0, sizeof c); ows_hdr(&c.h, PH_OWN_CHUNK, sizeof c, "badmsg", 0xCCCC);
    c.gen = 1; c.tile = 9; c.n = OWS_CHUNK;
    shim_raw(&a.sh, &c, sizeof c);              // tile out of range
    c.tile = 0; c.idx = 16; shim_raw(&a.sh, &c, sizeof c);
    c.idx = 0; c.n = 10; shim_raw(&a.sh, &c, sizeof c);
    c.n = OWS_CHUNK; shim_raw(&a.sh, &c, 100);  // short
    struct ph_own_begin b; memset(&b, 0, sizeof b); ows_hdr(&b.h, PH_OWN_BEGIN, sizeof b, "badmsg", 0xCCCC);
    b.gen = 1; b.tiles = 9; shim_raw(&a.sh, &b, sizeof b);   // wrong shape: FAILED BAD
    ows_hdr(&b.h, PH_OWN_BEGIN, sizeof b, "nobody", 1); b.tiles = OWS_TILES; shim_raw(&a.sh, &b, sizeof b);   // not registered
    run_for(as, 1, 0.2);
    struct report r = report();
    CHECK(!r.stage_used[0] && !r.stage_used[1] && r.submits == 0, "malformed made a stage");
    // a tile whose bytes don't match its hash: sent again, then fails after OWS_HOST_HASH_TRIES
    draw(snap, 70);
    ows_client_begin(&a.c, snap, now_s());
    a.c.hash[3] ^= 1;   // (the hashes in BEGIN are wrong for tile 3 from the next poll on: but gen's BEGIN already went)
    a.c.gen++; ows_client_send_begin(&a.c, now_s()); a.c.state = OWS_SENDING; a.c.acked = 0; a.c.seq = 0;
    memset(a.c.pending, 0, sizeof a.c.pending);
    int got = RUN_UNTIL(as, 1, 3, ows_client_state(&a.c) == OWS_FAILED);
    r = report();
    CHECK(got && ows_client_code(&a.c) == OWS_C_HASH && r.submits == 0, "hash: %d code %d submits %d", ows_client_state(&a.c), ows_client_code(&a.c), r.submits);
    app_close_sock(&a); host_stop();
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    struct { const char *name; void (*fn)(void); } T[] = {
        {"all_eight", t_all_eight}, {"drop_reorder_dup", t_drop_reorder_dup}, {"retry_replay", t_retry_replay},
        {"busy", t_busy}, {"close_in_flight", t_close_in_flight}, {"stale_ready", t_stale_ready},
        {"switched_app", t_switched_app}, {"old_hosts", t_old_hosts}, {"refused_lost", t_refused_lost},
        {"bad_messages", t_bad_messages} };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        if (argc > 1 && strcmp(argv[1], T[i].name)) continue;
        int before = fails;
        double t0 = now_s();
        T[i].fn();
        printf("%-18s %s (%.2f s)\n", T[i].name, fails == before ? "ok" : "FAILED", now_s() - t0);
        fflush(stdout);
    }
    return fails ? 1 : 0;
}
