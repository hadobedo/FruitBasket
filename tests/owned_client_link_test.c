// owned_client_link_test.c - the real sdk/runtime/client.c (its main loop as a thread, owned_client_link_shim.h) with
// a test app, against a fake phoned in this thread over UDP on 127.0.0.1: registration, acks, shown / hidden, the
// game's process, caps, PH_RESET-free re-registration (phone_variant), stop, and owned snapshots through the real
// owned_surface_host.h with a test provider that checks every byte. Built and run by tests/owned_client_link_test.py:
//   owned   client.c with FB_OWNED_PORTRAIT, a host with PH_CAP_OWNED: the whole phone_owned.h story
//   old     client.c with FB_OWNED_PORTRAIT, a host without PH_CAP_OWNED: refused, nothing owned on the wire
//   default client.c as shipped (no FB_OWNED_PORTRAIT), a host with PH_CAP_OWNED: nothing owned on the wire
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "phone.h"
#include "owned_surface_host.h"
#ifdef FB_OWNED_PORTRAIT
#include "phone_owned.h"
#endif

#define SLUG "ownlink"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s: ", __func__, __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
#define LOCK pthread_mutex_lock(&mx)
#define UNLOCK pthread_mutex_unlock(&mx)

// ---- the shim: /data -> the test's folder; sendto checked ----
static char root[512];
static const char *redir(const char *p, char *b, size_t n) {
    if (strncmp(p, "/data", 5)) return p;
    snprintf(b, n, "%s%s", root, p); return b;
}
#undef fopen
FILE *olt_fopen(const char *p, const char *m) { char b[1024]; return fopen(redir(p, b, sizeof b), m); }
int olt_mkdir(const char *p, mode_t m) { char b[1024]; return mkdir(redir(p, b, sizeof b), m); }
int olt_stat(const char *p, struct stat *st) { char b[1024]; return stat(redir(p, b, sizeof b), st); }
int olt_unlink(const char *p) { char b[1024]; return unlink(redir(p, b, sizeof b)); }
int olt_rename(const char *a, const char *c) { char b1[1024], b2[1024]; return rename(redir(a, b1, sizeof b1), redir(c, b2, sizeof b2)); }
static int eagain_left, eagain_done, owned_sends, owned_blocking;   // (client thread writes; under mx)
ssize_t olt_sendto(int fd, const void *buf, size_t n, int flags, const struct sockaddr *to, socklen_t len) {
    const struct ph_hdr *h = buf;
    if (n >= sizeof *h && h->type >= PH_OWN_BEGIN && h->type <= PH_OWN_CANCEL) {
        LOCK; owned_sends++;
        if (!(flags & MSG_DONTWAIT)) owned_blocking++;
        int fail = h->type == PH_OWN_CHUNK && eagain_left > 0 && owned_sends % 3 == 1;
        if (fail) { eagain_left--; eagain_done++; }
        UNLOCK;
        if (fail) { errno = EAGAIN; return -1; }
    }
    return sendto(fd, buf, n, flags, to, len);
}
// what client.c needs from the console
void kwrap_enable(void) {}
int sceUserServiceInitialize(void *p) { (void)p; return 0; }
int sceUserServiceGetForegroundUser(int32_t *id) { *id = 1; return 0; }
int sceUserServiceGetInitialUser(int32_t *id) { *id = 1; return 0; }
int sceSystemServiceLaunchWebBrowser(const char *uri, void *p) { (void)uri; (void)p; return 0; }
struct notify_req;
int sceKernelSendNotificationRequest(int a, struct notify_req *r, size_t n, int b) { (void)a; (void)r; (void)n; (void)b; return 0; }
int kernel_proc_copyout(pid_t pid, intptr_t addr, void *buf, size_t n) { (void)pid; (void)addr; (void)buf; (void)n; return -1; }
int kernel_proc_copyin(pid_t pid, const void *buf, intptr_t addr, size_t n) { (void)pid; (void)buf; (void)addr; (void)n; return -1; }
int client_main(void);

// ---- the snapshot pattern: seed s, tile t; the first 8 bytes say which ----
static uint64_t xs(uint64_t *x) { *x ^= *x << 13; *x ^= *x >> 7; *x ^= *x << 17; return *x; }
static void draw_tile(uint8_t *p, uint32_t seed, int t) {
    uint64_t x = 0x9E3779B97F4A7C15ull * (seed * 8u + (unsigned)t + 1);
    for (size_t i = 0; i < OWS_TILE_BYTES; i += 8) { uint64_t v = xs(&x); memcpy(p + i, &v, 8); }
    uint64_t id = (uint64_t)seed << 8 | (unsigned)t; memcpy(p, &id, 8);
}
static void draw(uint8_t *snap, uint32_t seed) { for (int t = 0; t < OWS_TILES; t++) draw_tile(snap + (size_t)t * OWS_TILE_BYTES, seed, t); }

// ---- the app (client.c's thread) ----
enum { CMD_NONE, CMD_SUBMIT, CMD_CANCEL, CMD_VARIANT };
static struct {
    int ticks, cmd, arg, result, done;
    int hidden_ready, game_ready, early_ready;   // violations seen on the app's side
    int game_evs, game_state, game_why;          // the app's view when PHONE_EV_GAME arrives
    int ready, seed; uint32_t id;
    double epoch;    // the latest submit / hide / game change / re-registration: a READY must be confirmed after it
#ifdef FB_OWNED_PORTRAIT
    struct phone_owned_status st;
#endif
} A;
static struct { double t; uint32_t token; int seed; } confirm;   // the host provider's latest confirmation (under mx)
__attribute__((unused)) static uint8_t app_snap[OWS_BYTES];

void app_init(void) {}
void app_tick(double now) {
    (void)now;
    LOCK; int cmd = A.cmd, arg = A.arg; UNLOCK;
#ifdef FB_OWNED_PORTRAIT
    int result = 0;
    if (cmd == CMD_SUBMIT) {
        draw(app_snap, (uint32_t)arg);
        double t = phone_now();
        result = phone_owned_submit(app_snap, sizeof app_snap);
        LOCK; if (result > 0 && ((uint32_t)result != A.id || arg != A.seed)) { A.epoch = t; A.seed = arg; A.id = (uint32_t)result; } UNLOCK;
    } else if (cmd == CMD_CANCEL) {
        phone_owned_cancel();
        result = phone_owned_ready(A.id);   // (must be 0 at once)
    } else if (cmd == CMD_VARIANT) { LOCK; A.epoch = phone_now(); UNLOCK; phone_variant(arg); }
    struct phone_owned_status st; phone_owned_status(&st);
    int ready = phone_owned_ready(st.snapshot);
    LOCK;
    if (ready && !A.ready && (confirm.seed != A.seed || confirm.t < A.epoch)) {
        A.early_ready++; fprintf(stderr, "early READY: seed %d confirmed %d at %.3f, epoch %.3f\n", A.seed, confirm.seed, confirm.t, A.epoch); }
    if (ready && st.ready != OWS_ALL) A.early_ready++;
    A.st = st; A.ready = ready;
    if (cmd) { A.result = result; A.done = cmd; A.cmd = CMD_NONE; }
    A.ticks++;
    UNLOCK;
#else
    (void)arg;
    LOCK; if (cmd) { A.result = 0; A.done = cmd; A.cmd = CMD_NONE; } A.ticks++; UNLOCK;
#endif
}
void app_event(int ev) {
#ifdef FB_OWNED_PORTRAIT
    if (ev == PHONE_EV_HIDDEN || ev == PHONE_EV_GAME) {
        int r = phone_owned_ready(A.id);
        struct phone_owned_status st; phone_owned_status(&st);
        LOCK; A.epoch = phone_now(); if (r) { if (ev == PHONE_EV_GAME) A.game_ready++; else A.hidden_ready++; } A.ready = 0;
        if (ev == PHONE_EV_GAME) { A.game_evs++; A.game_state = st.state; A.game_why = st.why; }
        UNLOCK;
    }
#else
    (void)ev;
#endif
}

// ---- the fake phoned ----
static int hs; static struct sockaddr_in app_addr;
static struct { int registered, shown, regs, byes, quiet; uint32_t token, caps, game; double caps_off_t; } H;
static struct { int begins, chunks, cancels, after_off, seq_cancel, seq_bye, seq; uint32_t gens[64]; int ngens; } W;
static struct { int hold, submits, tiles_ok, tiles_bad, releases, held[OWS_HOST_STAGES], seed[OWS_HOST_STAGES]; } P;
static struct ows_host oh;

static int tp_submit(void *ctx, int st, const char *slug, uint32_t gen, const uint8_t *tiles) {
    (void)ctx; (void)slug; (void)gen;
    static uint8_t want[OWS_TILE_BYTES];
    uint64_t id; memcpy(&id, tiles, 8);
    uint32_t seed = (uint32_t)(id >> 8);
    for (int t = 0; t < OWS_TILES; t++) {
        draw_tile(want, seed, t);
        if (memcmp(want, tiles + (size_t)t * OWS_TILE_BYTES, OWS_TILE_BYTES)) P.tiles_bad++; else P.tiles_ok++;
    }
    P.submits++; P.held[st] = 1; P.seed[st] = (int)seed;
    return OWS_P_OK;
}
static int tp_poll(void *ctx, int st, uint32_t gen) {
    (void)ctx; (void)gen;
    if (!P.held[st]) return -1;
    if (P.hold) return 0x0F;
    LOCK; if (confirm.seed != P.seed[st] || confirm.token != oh.st[st].token) { confirm.t = phone_now(); confirm.seed = P.seed[st]; confirm.token = oh.st[st].token; } UNLOCK;
    return OWS_ALL;
}
static void tp_release(void *ctx, int st, uint32_t gen) {
    (void)ctx; (void)gen; P.held[st] = 0; P.releases++;
    LOCK; confirm.seed = 0; UNLOCK;
}
static const struct ows_provider provider = { tp_submit, tp_poll, tp_release, NULL };
static int app_ok(void *ctx, const char *slug, uint32_t token) { (void)ctx; return H.registered && !strcmp(slug, SLUG) && token == H.token; }
static void reply(void *ctx, const struct sockaddr_in *to, const void *m, size_t n) { (void)ctx; sendto(hs, m, n, 0, (const struct sockaddr *)to, sizeof *to); }

static void host_hdr(struct ph_hdr *h, int type, size_t len) {
    memset(h, 0, sizeof *h); h->type = (uint8_t)type; h->ver = PH_VER; h->len = (uint16_t)len; h->token = H.token;
    strncpy(h->slug, SLUG, sizeof h->slug - 1);
}
static void send_ack(void) {
    if (!H.registered || H.quiet) return;
    struct ph_ack a; memset(&a, 0, sizeof a); host_hdr(&a.h, PH_ACK, sizeof a);
    a.app_id = 7; a.have_screen = 1; a.live = 1; a.focused = (uint8_t)H.shown; a.open = 1; a.pics = 0xFFFFFFFFu;
    a.caps = H.caps; a.game = (int32_t)H.game; a.shown = (uint8_t)H.shown;
    sendto(hs, &a, sizeof a, 0, (struct sockaddr *)&app_addr, sizeof app_addr);
}
static void send_event(int ev) {
    struct ph_event e; memset(&e, 0, sizeof e); host_hdr(&e.h, PH_EVENT, sizeof e); e.ev = (uint8_t)ev;
    sendto(hs, &e, sizeof e, 0, (struct sockaddr *)&app_addr, sizeof app_addr);
}
static void send_stale_ready(uint32_t gen) {   // a READY for gen as the host would send it, from a seq far ahead
    static uint32_t seq = 0x40000000u;
    struct ph_own_status m; memset(&m, 0, sizeof m); host_hdr(&m.h, PH_OWN_STATUS, sizeof m);
    m.gen = gen; m.seq = ++seq; m.state = OWS_S_READY; m.ready = OWS_ALL;
    for (int i = 0; i < OWS_CHUNKS / 32; i++) m.have[i] = ~0u;
    sendto(hs, &m, sizeof m, 0, (struct sockaddr *)&app_addr, sizeof app_addr);
}
static void pump(double secs) {   // be phoned for this long
    double end = phone_now() + secs;
    static uint8_t b[sizeof(struct ph_pic) + 256];
    do {
        struct pollfd pf = { hs, POLLIN, 0 }; poll(&pf, 1, 2);
        for (;;) {
            struct sockaddr_in from; socklen_t fl = sizeof from;
            ssize_t n = recvfrom(hs, b, sizeof b, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
            if (n < (ssize_t)sizeof(struct ph_hdr)) break;
            const struct ph_hdr *h = (const struct ph_hdr *)b;
            if (h->ver != PH_VER) continue;
            double now = phone_now();
            if (h->type >= PH_OWN_BEGIN && h->type <= PH_OWN_CANCEL) {
                if (!(H.caps & PH_CAP_OWNED) && (H.caps_off_t == 0 || now - H.caps_off_t > 0.1)) W.after_off++;
                if (h->type == PH_OWN_BEGIN) {
                    W.begins++; uint32_t g = ((const struct ph_own_begin *)b)->gen; int seen = 0;
                    for (int i = 0; i < W.ngens; i++) seen |= W.gens[i] == g;
                    if (!seen && W.ngens < 64) W.gens[W.ngens++] = g;
                } else if (h->type == PH_OWN_CHUNK) W.chunks++;
                else { W.cancels++; W.seq_cancel = ++W.seq; }
                if (H.caps & PH_CAP_OWNED) ows_host_receive(&oh, b, (size_t)n, &from, now);
                continue;
            }
            if (h->type == PH_REG) {
                if (H.registered && h->token != H.token) ows_host_app_gone(&oh, SLUG);   // (host.c: a new run replaces the old)
                H.registered = 1; H.token = h->token; app_addr = from; H.regs++;
                send_ack();
            } else if (h->type == PH_PING && H.registered && h->token == H.token) send_ack();
            else if (h->type == PH_BYE) { H.byes++; W.seq_bye = ++W.seq; H.registered = 0; ows_host_app_gone(&oh, SLUG); }
        }
        ows_host_tick(&oh, phone_now());
    } while (phone_now() < end);
}
#define WAIT(cond, secs, ...) do { double _e = phone_now() + (secs); while (!(cond) && phone_now() < _e) pump(0.005); \
    CHECK(cond, __VA_ARGS__); } while (0)
static int app(int cmd, int arg) {   // run a command in the app's next tick: its result
    LOCK; A.cmd = cmd; A.arg = arg; A.done = 0; UNLOCK;
    double e = phone_now() + 2;
    for (;;) { LOCK; int d = A.done; UNLOCK; if (d || phone_now() > e) break; pump(0.005); }
    LOCK; int r = A.result, d = A.done; UNLOCK;
    CHECK(d == cmd, "command %d not run", cmd);
    return r;
}
static void set_shown(int s) { H.shown = s; send_event(s ? PH_EV_SHOWN : PH_EV_HIDDEN); send_ack(); }
static void set_caps(uint32_t c) { if ((H.caps & PH_CAP_OWNED) && !(c & PH_CAP_OWNED)) H.caps_off_t = phone_now(); H.caps = c; send_ack(); }
#define APPV(field) ({ LOCK; __typeof__(A.field) _v = A.field; UNLOCK; _v; })

static void stop_app(pthread_t th) {
    char p[1024]; snprintf(p, sizeof p, "%s" FB_APPS "/" SLUG "/stop", root);
    FILE *f = fopen(p, "w"); CHECK(f, "stop file %s", p); if (f) fclose(f);
    WAIT(H.byes, 3, "no BYE after the stop trigger");
    pthread_join(th, NULL);
}

static void *client_thread(void *arg) { (void)arg; client_main(); return NULL; }

int main(int argc, char **argv) {
    const char *mode = argc > 2 ? argv[1] : "";
    snprintf(root, sizeof root, "%s", argc > 2 ? argv[2] : ".");
    char d[1024]; snprintf(d, sizeof d, "%s/data", root); mkdir(d, 0777);
    hs = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in me; memset(&me, 0, sizeof me); me.sin_family = AF_INET; me.sin_port = htons(PH_PORT); me.sin_addr.s_addr = htonl(0x7f000001);
    if (hs < 0 || bind(hs, (struct sockaddr *)&me, sizeof me)) { perror("bind"); return 2; }
    int big = 4 << 20; setsockopt(hs, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    ows_host_init(&oh, &provider, app_ok, reply, NULL);
    H.game = 100;
    H.caps = PH_CAP_EXT | PH_CAP_SHOWN | (strcmp(mode, "old") ? PH_CAP_OWNED : 0);
    pthread_t th; pthread_create(&th, NULL, client_thread, NULL);
    WAIT(H.registered && APPV(ticks) > 1, 4, "the app didn't register");

    if (!strcmp(mode, "default") || !strcmp(mode, "old")) {
#ifdef FB_OWNED_PORTRAIT
        set_shown(1); pump(0.3);
        int r = app(CMD_SUBMIT, 9);
        CHECK(r == PHONE_OWNED_E_OLDHOST, "old host: submit %d", r);
        CHECK(APPV(st.route) == PHONE_OWNED_ROUTE_OFF && !APPV(ready), "old host: route %d", APPV(st.route));
#else
        set_shown(1);
#endif
        pump(1.0);
        stop_app(th);
        CHECK(W.begins + W.chunks + W.cancels == 0, "%s: owned messages %d/%d/%d", mode, W.begins, W.chunks, W.cancels);
        LOCK; CHECK(owned_sends == 0 && !eagain_done && !owned_blocking, "%s: owned sends %d", mode, owned_sends); UNLOCK;
        printf("owned_client_link %s: %s\n", mode, fails ? "FAILED" : "ok");
        return fails ? 1 : 0;
    }
#ifdef FB_OWNED_PORTRAIT
    // hidden: refused, nothing sent
    pump(0.2);
    CHECK(APPV(st.route) == PHONE_OWNED_ROUTE_HIDDEN, "route %d", APPV(st.route));
    int r = app(CMD_SUBMIT, 1);
    CHECK(r == PHONE_OWNED_E_HIDDEN, "hidden submit %d", r);
    CHECK(W.begins + W.chunks == 0, "sent while hidden");

    // on screen: sent (through EAGAINs), held by the provider: never ready early; then confirmed: ready
    set_shown(1);
    WAIT(APPV(st.route) == PHONE_OWNED_ROUTE_ON, 1, "route on");
    P.hold = 1; LOCK; eagain_left = 20; UNLOCK;
    uint32_t id1 = (uint32_t)app(CMD_SUBMIT, 1);
    CHECK((int)id1 > 0, "submit %d", (int)id1);
    WAIT(P.submits == 1, 3, "the provider got no snapshot (chunks %d)", W.chunks);
    pump(0.4);
    CHECK(!APPV(ready) && APPV(st.state) == PHONE_OWNED_WAITING && APPV(st.chunks) == OWS_CHUNKS, "held: ready %d state %d chunks %d",
          APPV(ready), APPV(st.state), APPV(st.chunks));
    LOCK; CHECK(eagain_done > 0, "no EAGAIN injected"); UNLOCK;
    P.hold = 0;
    WAIT(APPV(ready), 2, "not ready: state %d code %d", APPV(st.state), APPV(st.code));
    CHECK(P.tiles_ok == 8 && !P.tiles_bad, "tiles ok %d bad %d", P.tiles_ok, P.tiles_bad);
    CHECK(APPV(st.ready) == OWS_ALL && APPV(st.snapshot) == id1 && APPV(st.why) == PHONE_OWNED_WHY_NONE, "status");

    // the same bytes again: the same snapshot, nothing new on the wire
    int gens = W.ngens;
    CHECK((uint32_t)app(CMD_SUBMIT, 1) == id1, "resubmit gave another id");
    pump(0.2);
    CHECK(W.ngens == gens && APPV(ready), "resubmit sent a new gen");

    // off screen: not ready before the app hears it, cancelled on the host
    int cancels = W.cancels, rel = P.releases;
    H.shown = 0; send_event(PH_EV_HIDDEN);   // (the event alone: the next ack would say it too, up to a second later)
    WAIT(APPV(st.state) == PHONE_OWNED_IDLE && P.releases > rel, 0.3, "hidden: state %d releases %d", APPV(st.state), P.releases);
    CHECK(W.cancels > cancels && !APPV(ready) && APPV(st.why) == PHONE_OWNED_WHY_HIDDEN && APPV(st.route) == PHONE_OWNED_ROUTE_HIDDEN,
          "hidden: cancels %d why %d", W.cancels, APPV(st.why));
    CHECK(app(CMD_SUBMIT, 2) == PHONE_OWNED_E_HIDDEN, "submit while hidden");

    // a new registration (phone_variant: a new token, no PH_RESET): not ready at once, sent again, ready again
    set_shown(1);
    WAIT(APPV(st.route) == PHONE_OWNED_ROUTE_ON, 1, "route on again");
    uint32_t id2 = (uint32_t)app(CMD_SUBMIT, 2);
    CHECK(id2 > id1, "id2 %u", id2);
    WAIT(APPV(ready), 3, "seed 2 not ready");
    uint32_t tok = H.token; int regs = H.regs, subs = P.submits; rel = P.releases;
    app(CMD_VARIANT, 1);   // (re-registers after this tick: from then on a READY needs a confirmation after it, A.epoch)
    WAIT(H.regs > regs && H.token != tok, 3, "no new registration");
    WAIT(P.submits > subs && APPV(ready), 3, "not sent again after re-registering: state %d", APPV(st.state));
    CHECK(P.releases > rel, "the old registration's snapshot wasn't released");
    CHECK(APPV(st.snapshot) == id2 && APPV(st.why) == PHONE_OWNED_WHY_NONE, "after re-registering: id %u why %d", APPV(st.snapshot), APPV(st.why));
    CHECK(P.tiles_bad == 0, "bad tiles");

    // another game process, same registration (same token, still shown, no PH_EV_HIDDEN): cancelled before the app
    // hears PHONE_EV_GAME, and a stale READY for the old gen sent right behind the ack (same batch) never counts
    cancels = W.cancels; tok = H.token; regs = H.regs;
    int early = APPV(early_ready), gevs = APPV(game_evs);
    CHECK(APPV(ready) && W.ngens > 0, "not ready before the game change");
    uint32_t old_gen = W.gens[W.ngens - 1];
    H.game = 101; send_ack(); send_stale_ready(old_gen);
    WAIT(APPV(game_evs) > gevs, 1, "no PHONE_EV_GAME");
    CHECK(APPV(game_state) == PHONE_OWNED_CANCELLING && APPV(game_why) == PHONE_OWNED_WHY_GAME,
          "game: at the event state %d why %d", APPV(game_state), APPV(game_why));
    send_stale_ready(old_gen);   // (again, while the CANCEL is in flight)
    WAIT(APPV(st.state) == PHONE_OWNED_IDLE, 2, "game: state %d", APPV(st.state));
    CHECK(W.cancels > cancels && !APPV(ready) && APPV(st.why) == PHONE_OWNED_WHY_GAME, "game: why %d", APPV(st.why));
    send_stale_ready(old_gen);   // (and once it's idle)
    pump(0.3);
    CHECK(!APPV(ready) && APPV(st.state) == PHONE_OWNED_IDLE && APPV(st.route) == PHONE_OWNED_ROUTE_ON, "game: stale READY: ready %d state %d route %d",
          APPV(ready), APPV(st.state), APPV(st.route));
    CHECK(APPV(early_ready) == early && !APPV(game_ready), "game: early %d game %d", APPV(early_ready), APPV(game_ready));
    CHECK(H.token == tok && H.regs == regs && H.shown == 1, "game: re-registered or hidden (token %x regs %d)", H.token, H.regs);

    // the cap goes: not ready, failed, nothing more on the wire, refused; it comes back: fine again
    uint32_t id3 = (uint32_t)app(CMD_SUBMIT, 3);
    WAIT(APPV(ready) && APPV(st.snapshot) == id3, 3, "seed 3 not ready");
    set_caps(PH_CAP_EXT | PH_CAP_SHOWN);
    WAIT(!APPV(ready) && APPV(st.state) == PHONE_OWNED_FAILED, 1, "cap lost: state %d", APPV(st.state));
    CHECK(APPV(st.code) == PHONE_OWNED_C_NOHOST && APPV(st.why) == PHONE_OWNED_WHY_HOST && APPV(st.route) == PHONE_OWNED_ROUTE_OFF,
          "cap lost: code %d why %d route %d", APPV(st.code), APPV(st.why), APPV(st.route));
    CHECK(app(CMD_SUBMIT, 4) == PHONE_OWNED_E_OLDHOST, "submit without the cap");
    pump(1.3);   // (past a READY keepalive)
    CHECK(W.after_off == 0, "owned messages after the cap went: %d", W.after_off);
    ows_host_app_gone(&oh, SLUG);   // (a host without the cap has no stage)
    set_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_OWNED);
    WAIT(APPV(st.route) == PHONE_OWNED_ROUTE_ON, 1, "cap back");
    CHECK(!APPV(ready), "ready after the cap came back, before a new snapshot");

    // phone_owned_cancel: not ready in the same tick, cancelled on the host
    uint32_t id4 = (uint32_t)app(CMD_SUBMIT, 4);
    WAIT(APPV(ready) && APPV(st.snapshot) == id4, 3, "seed 4 not ready");
    cancels = W.cancels;
    CHECK(app(CMD_CANCEL, 0) == 0, "ready right after cancel");
    WAIT(APPV(st.state) == PHONE_OWNED_IDLE && W.cancels > cancels, 2, "cancel: state %d", APPV(st.state));
    CHECK(APPV(st.why) == PHONE_OWNED_WHY_APP && !APPV(ready), "cancel: why %d", APPV(st.why));

    // stop: a CANCEL before the BYE
    uint32_t id5 = (uint32_t)app(CMD_SUBMIT, 5);
    WAIT(APPV(ready) && APPV(st.snapshot) == id5, 3, "seed 5 not ready");
    stop_app(th);
    CHECK(W.seq_cancel && W.seq_cancel < W.seq_bye, "stop: cancel %d bye %d", W.seq_cancel, W.seq_bye);
    LOCK;
    CHECK(!owned_blocking, "%d owned sends without MSG_DONTWAIT", owned_blocking);
    CHECK(!A.early_ready && !A.hidden_ready && !A.game_ready, "early %d hidden %d game %d", A.early_ready, A.hidden_ready, A.game_ready);
    UNLOCK;
    CHECK(P.tiles_bad == 0 && P.tiles_ok == 8 * P.submits, "tiles ok %d bad %d submits %d", P.tiles_ok, P.tiles_bad, P.submits);
    printf("owned_client_link owned: %s (%d snapshots, %d chunks, %d EAGAINs, %d cancels)\n", fails ? "FAILED" : "ok",
           P.submits, W.chunks, eagain_done, W.cancels);
#else
    fprintf(stderr, "owned mode needs FB_OWNED_PORTRAIT\n"); fails++;
#endif
    return fails ? 1 : 0;
}
