// owned_host_link_test.c - host.c's owned portrait section (FB_OWNED_PORTRAIT) as phoned runs it: the section itself is
// cut out of host.c by tests/owned_host_link_test.py and put in at the OWNED marker below, with the test provider
// (owned_host_link_provider.h) as its FB_OWNED_PORTRAIT_PROVIDER, and host.c's own live_page_visible at the VISIBLE
// marker. Around them, the few host.c pieces they use (the app table, g_active, g_inapp, g_vpage, live(), g_mlost, the
// socket, app_find, reply), a pump that routes datagrams the way net_poll does and a shown_tick stand-in. Apps are
// owned_surface_client.h over real UDP on 127.0.0.1, one process, a virtual clock.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include "proto.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: %s: ", __func__, __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static char g_lastlog[256];
static int g_quiet = 1;
static void L(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vsnprintf(g_lastlog, sizeof g_lastlog, fmt, ap); va_end(ap); if (!g_quiet) printf("  log: %s\n", g_lastlog); }

// ---- what the section uses from host.c ----
#define NAPPS 8
struct app { int used, ready, legacy_page, shown, stale; uint8_t live_picture, live_page; char slug[24]; uint32_t token; struct sockaddr_in addr; };
static struct app A[NAPPS];
static int g_sock = -1, g_active = -1;
static int g_inapp = 1, g_vpage, g_mlost, g_models = 1;   // the phone open in the app, its page, the models lost / there
static int live(void) { return g_models; }
static struct app *app_find(const char *slug) { for (int k = 0; k < NAPPS; k++) if (A[k].used && !strncmp(A[k].slug, slug, 24)) return &A[k]; return NULL; }
/*@VISIBLE@*/
static void shown_sync(void) {   // shown_tick's a->shown (phoned works it out after owned_tick, as pass() does)
    for (int k = 0; k < NAPPS; k++) A[k].shown = A[k].used && A[k].ready && g_active == k && g_inapp && live();
}
static void fg(int k) { g_active = k; shown_sync(); }   // app k in the foreground, a loop already past

/*@OWNED@*/

static int acks;   // acks sent (owned_tick: the caps changed)
static void reply(struct app *a, const struct sockaddr_in *to, int type, const char *slug, uint32_t token) {
    struct ph_ack m; memset(&m, 0, sizeof m);
    m.h.type = (uint8_t)type; m.h.ver = PH_VER; m.h.len = sizeof m; m.h.token = token; strncpy(m.h.slug, slug, sizeof m.h.slug - 1);
    m.caps = PH_CAP_EXT;
    if (!(a && a->legacy_page)) m.caps |= owned_caps();   // (as host.c's reply)
    acks++;
    sendto(g_sock, &m, sizeof m, 0, (const struct sockaddr *)to, sizeof *to);
}

// ---- apps ----
#include "owned_surface_client.h"
#define NAPP 3
static struct tapp { int sock; struct sockaddr_in addr; struct ows_client c; uint32_t caps; int statuses, noapp, failed_refused; } ap[NAPP];
static struct sockaddr_in host_addr;
static double T;
static uint8_t snap[OWS_BYTES];

static int app_send(void *ctx, const void *msg, size_t len) {
    struct tapp *p = ctx;
    return sendto(p->sock, msg, len, 0, (const struct sockaddr *)&host_addr, sizeof host_addr) < 0 ? -1 : 0;
}
static int udp(struct sockaddr_in *out) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    int rb = 4 << 20; setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rb, sizeof rb);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(s, (struct sockaddr *)&a, sizeof a)) { perror("bind"); exit(2); }
    socklen_t l = sizeof *out; getsockname(s, (struct sockaddr *)out, &l);
    fcntl(s, F_SETFL, O_NONBLOCK);
    return s;
}
static void reg(int i, const char *slug, uint32_t token) {   // app i registered in slot i (as net_poll's PH_REG)
    struct app *a = &A[i]; memset(a, 0, sizeof *a);
    a->used = a->ready = 1; a->live_picture = 1; a->live_page = 0; strncpy(a->slug, slug, sizeof a->slug - 1); a->token = token; a->addr = ap[i].addr;
    reply(a, &a->addr, PH_ACK, a->slug, a->token);
}
static void drop(int i) {   // as app_drop: owned_app_gone(slug), the slot cleared, g_active left
    owned_app_gone(A[i].slug);
    memset(&A[i], 0, sizeof A[i]);
    if (g_active == i) g_active = -1;
}

// one loop pass: apps tick and read; phoned reads (net_poll's routing) and ticks
static void pass(void) {
    union { struct ph_hdr h; uint8_t b[sizeof(struct ph_pic) + 64]; } m;
    for (int i = 0; i < NAPP; i++) {
        if (ap[i].c.send) ows_client_tick(&ap[i].c, T);
    }
    struct sockaddr_in from; socklen_t fl;
    for (int guard = 0; guard < 64; guard++) {
        fl = sizeof from; ssize_t n = recvfrom(g_sock, &m, sizeof m, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
        if (n < (ssize_t)sizeof(struct ph_hdr) || m.h.ver != PH_VER) break;
        m.h.slug[sizeof m.h.slug - 1] = 0;
        if (m.h.type == PH_OWN_BEGIN || m.h.type == PH_OWN_CHUNK || m.h.type == PH_OWN_CANCEL) { owned_receive(&m, (size_t)n, &from, T); continue; }
    }
    owned_tick(T);
    shown_sync();
    for (int i = 0; i < NAPP; i++) for (;;) {
        ssize_t n = recv(ap[i].sock, &m, sizeof m, MSG_DONTWAIT);
        if (n < (ssize_t)sizeof(struct ph_hdr)) break;
        if (m.h.type == PH_ACK) {
            const struct ph_ack *k = (const void *)&m; ap[i].caps = k->caps;
            if (ap[i].c.send) ows_client_identity(&ap[i].c, k->h.slug, k->h.token, k->caps, 1, T);
        } else if (m.h.type == PH_OWN_STATUS) {
            const struct ph_own_status *s = (const void *)&m;
            ap[i].statuses++;
            if (s->state == OWS_S_NOAPP) ap[i].noapp++;
            if (s->state == OWS_S_FAILED && s->code == OWS_C_REFUSED) ap[i].failed_refused++;
            if (ap[i].c.send) ows_client_receive(&ap[i].c, &m, (size_t)n, T);
        }
    }
    T += 0.01;
}
static void run(double secs) { double end = T + secs; while (T < end) { pass(); usleep(200); } }
static void raw_begin(int i, const char *slug, uint32_t token, uint32_t gen) {
    struct ph_own_begin b; memset(&b, 0, sizeof b);
    ows_hdr(&b.h, PH_OWN_BEGIN, sizeof b, slug, token);
    b.gen = gen; b.tiles = OWS_TILES; b.fmt = OWS_FMT_BC7; b.tile_w = OWS_TILE_W; b.tile_h = OWS_TILE_H;
    b.chunk = OWS_CHUNK; b.tile_bytes = OWS_TILE_BYTES;
    app_send(&ap[i], &b, sizeof b);
}
static int stage_used(void) { return g_ows && g_ows->st[0].used; }
static void raw_chunk(const char *slug, uint32_t token, uint32_t gen, int tile, int idx) {   // straight into owned_receive
    static struct ph_own_chunk c; memset(&c, 0, sizeof c);
    ows_hdr(&c.h, PH_OWN_CHUNK, sizeof c, slug, token);
    c.gen = gen; c.tile = (uint8_t)tile; c.idx = (uint8_t)idx; c.n = OWS_CHUNK;
    owned_receive(&c, sizeof c, &ap[0].addr, T);
}
static void client(int i) { ows_client_init(&ap[i].c, app_send, &ap[i]); ows_client_identity(&ap[i].c, A[i].slug, A[i].token, ap[i].caps, 1, T); }

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "-v")) g_quiet = 0;
    g_sock = udp(&host_addr);
    for (int i = 0; i < NAPP; i++) ap[i].sock = udp(&ap[i].addr);
    for (size_t i = 0; i < sizeof snap; i++) snap[i] = (uint8_t)(i * 2654435761u >> 13);
    CHECK(OWS_HOST_STAGES == 1, "one stage: the names are global");

    // 1. no provider: no memory, no caps, BEGIN answered (foreground: FAILED/REFUSED; others: NOAPP), CHUNK ignored
    reg(0, "alpha", 0x1111); reg(1, "beta", 0x2222);
    fg(0);
    run(0.05);
    CHECK(!g_ows, "no stage memory without a provider");
    CHECK(!(ap[0].caps & PH_CAP_OWNED) && !(ap[1].caps & PH_CAP_OWNED), "no cap: %x %x", ap[0].caps, ap[1].caps);
    raw_begin(0, "alpha", 0x1111, 1); raw_begin(1, "beta", 0x2222, 1); raw_begin(2, "gamma", 0x3333, 1);
    run(0.05);
    CHECK(ap[0].failed_refused == 1 && ap[1].noapp == 1 && ap[2].noapp == 1, "%d %d %d", ap[0].failed_refused, ap[1].noapp, ap[2].noapp);

    // 2. a provider: caps on (every app acked again at once), the foreground app's snapshot READY
    int a0 = acks; owned_link.on = 1;
    run(0.03);
    CHECK(g_ows && acks - a0 == 2, "acks %d", acks - a0);
    CHECK(ap[0].caps & PH_CAP_OWNED && ap[1].caps & PH_CAP_OWNED, "caps %x %x", ap[0].caps, ap[1].caps);
    client(0);
    CHECK(ows_client_begin(&ap[0].c, snap, T) > 0, "begin");
    run(0.5);
    CHECK(ows_client_ready(&ap[0].c), "alpha ready: state %d code %d", ows_client_state(&ap[0].c), ows_client_code(&ap[0].c));
    CHECK(owned_link.submits[1] == 1 && !strcmp(owned_link.slug, "alpha"), "submits %d", owned_link.submits[1]);

    // 3. identity: a wrong token, an unregistered slug, a datagram not from 127.0.0.1: nothing taken
    ap[1].noapp = ap[2].noapp = 0;
    raw_begin(1, "alpha", 0x9999, 7); raw_begin(2, "nobody", 1, 1);
    run(0.03);
    CHECK(ap[1].noapp == 1 && ap[2].noapp == 1, "%d %d", ap[1].noapp, ap[2].noapp);
    CHECK(stage_used() && g_ows->st[0].token == 0x1111 && g_ows->st[0].gen == ows_client_gen(&ap[0].c), "alpha keeps it");
    { struct ph_own_begin b; memset(&b, 0, sizeof b); ows_hdr(&b.h, PH_OWN_BEGIN, sizeof b, "alpha", 0x1111); b.gen = 50;
      struct sockaddr_in far = ap[0].addr; far.sin_addr.s_addr = htonl(0x0a000001);
      int st0 = ap[0].statuses; owned_receive(&b, sizeof b, &far, T); run(0.02);
      CHECK(g_ows->st[0].gen == ows_client_gen(&ap[0].c) && ap[0].statuses - st0 < 3, "a foreign source is ignored"); }

    // 4. a background app can't take the names; the foreground switch hands them over at once
    client(1); ows_client_begin(&ap[1].c, snap, T);
    run(0.05);
    CHECK(ows_client_state(&ap[1].c) == OWS_FAILED && ows_client_code(&ap[1].c) == OWS_C_NOHOST, "beta in the background: %d", ows_client_state(&ap[1].c));
    CHECK(ows_client_ready(&ap[0].c), "alpha still ready");
    fg(1);
    ows_client_begin(&ap[1].c, snap, T);
    run(0.5);
    CHECK(ows_client_ready(&ap[1].c), "beta ready in the foreground: %d", ows_client_state(&ap[1].c));
    CHECK(owned_link.releases[1] == 1 && owned_link.submits[1] == 2 && !strcmp(owned_link.slug, "beta"), "alpha released first: %d %d", owned_link.releases[1], owned_link.submits[1]);
    run(1.2);   // alpha's keepalive: NOAPP now
    CHECK(!ows_client_ready(&ap[0].c), "alpha no longer ready: %d", ows_client_state(&ap[0].c));

    // 5. foreground gone (g_active -1): the tick releases it
    fg(-1); run(0.03);
    CHECK(!stage_used() && owned_link.releases[1] == 2, "released: %d", owned_link.releases[1]);

    // 6. app dropped (app_drop) while it holds the names
    fg(1); ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c), "beta ready again");
    drop(1);
    CHECK(!stage_used() && owned_link.releases[1] == 3, "drop released: %d", owned_link.releases[1]);

    // 7. re-registration (a new token in the same slot: stage_swap) drops the old run's
    reg(1, "beta", 0x2223); fg(1); client(1); ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c), "beta's new run ready");
    A[1].token = 0x2224; owned_app_gone(A[1].slug);   // (stage_swap)
    CHECK(!stage_used() && owned_link.releases[1] == 4, "swap released: %d", owned_link.releases[1]);
    reg(1, "beta", 0x2224); shown_sync(); client(1);
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c), "ready after the swap");

    // 8. the game changed
    owned_drop_all("the game changed");
    CHECK(!stage_used() && owned_link.releases[1] == 5, "game change released: %d", owned_link.releases[1]);
    ows_client_begin(&ap[1].c, snap, T); run(0.5);

    // 9. a different provider: the old one releases, the new one gets the next snapshot
    owned_link.on = 2; run(0.03);
    CHECK(owned_link.releases[1] == 6 && !owned_link.held[1], "old provider released: %d", owned_link.releases[1]);
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c) && owned_link.submits[2] == 1, "new provider: %d", owned_link.submits[2]);

    // 10. the provider gone: released, caps off (acks), BEGIN refused; the memory stays (no churn)
    int a1 = acks; owned_link.on = 0; run(0.03);
    CHECK(owned_link.releases[2] == 1 && acks - a1 >= 2 && !(ap[1].caps & PH_CAP_OWNED), "off: %d %d %x", owned_link.releases[2], acks - a1, ap[1].caps);
    CHECK(!ows_client_ready(&ap[1].c), "not ready without a provider");
    ap[1].failed_refused = 0; raw_begin(1, "beta", 0x2224, 99); run(0.03);
    CHECK(ap[1].failed_refused == 1, "refused without a provider");

    // 11. busy, refused, lost
    owned_link.on = 1; run(0.03);
    owned_link.busy = 3; ows_client_begin(&ap[1].c, snap, T); run(1.0);
    CHECK(ows_client_ready(&ap[1].c), "ready after busy");
    owned_link.lose = 1; run(1.5); owned_link.lose = 0;
    CHECK(!ows_client_ready(&ap[1].c) && !owned_link.held[1], "lost: %d", ows_client_state(&ap[1].c));
    owned_link.refuse = 1; ows_client_begin(&ap[1].c, snap, T); run(0.5); owned_link.refuse = 0;
    CHECK(ows_client_state(&ap[1].c) == OWS_FAILED && ows_client_code(&ap[1].c) == OWS_C_REFUSED, "refused: %d", ows_client_code(&ap[1].c));

    // 12. the phone put away with beta still g_active (no CANCEL: the app isn't told): released on the next pass
    int r0 = owned_link.releases[1], s0 = owned_link.submits[1];
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c) && owned_link.submits[1] == s0 + 1, "ready before the phone goes away");
    uint32_t gen12 = ows_client_gen(&ap[1].c);
    g_inapp = 0; run(0.01);
    CHECK(g_active == 1 && !stage_used() && owned_link.releases[1] == r0 + 1 && !owned_link.held[1], "put away: released at once: %d", owned_link.releases[1] - r0);
    //     hidden: its keepalive / an old or new BEGIN get NOAPP, nothing taken
    ap[1].noapp = 0; raw_begin(1, "beta", 0x2224, gen12); raw_begin(1, "beta", 0x2224, gen12 + 5); run(0.05);
    CHECK(ap[1].noapp == 2 && !stage_used() && owned_link.submits[1] == s0 + 1, "hidden BEGINs: noapp %d", ap[1].noapp);
    run(1.2);
    CHECK(!ows_client_ready(&ap[1].c) && !stage_used(), "the app learns it's off: %d", ows_client_state(&ap[1].c));
    //     a stage still filling when the phone goes away: a late CHUNK (before any loop pass) frees it, takes nothing
    g_inapp = 1; shown_sync();
    raw_begin(1, "beta", 0x2224, gen12 + 10); run(0.01);
    CHECK(stage_used() && g_ows->st[0].state == OWS_S_RECEIVING, "receiving: %d", stage_used() ? g_ows->st[0].state : -1);
    g_inapp = 0;   // (no pass: the chunk lands first)
    raw_chunk("beta", 0x2224, gen12 + 10, 0, 0);
    CHECK(!stage_used(), "a hidden app's CHUNK finds no stage");
    for (int t = 0; t < OWS_TILES; t++) for (int i = 0; i < OWS_TILE_CHUNKS; i++) raw_chunk("beta", 0x2224, gen12 + 10, t, i);
    CHECK(!stage_used() && owned_link.submits[1] == s0 + 1, "nothing submitted while hidden: %d", owned_link.submits[1] - s0);
    //     back on screen: a fresh BEGIN works
    g_inapp = 1; run(0.02);
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c) && owned_link.submits[1] == s0 + 2, "fresh after reopen: %d %d", ows_client_state(&ap[1].c), owned_link.submits[1] - s0);

    // 13. another page of the app on screen (not its live page): released
    r0 = owned_link.releases[1];
    g_vpage = 1; run(0.01);
    CHECK(!stage_used() && owned_link.releases[1] == r0 + 1, "other page: released");
    g_vpage = 0; run(0.02);
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c), "live page again: ready");

    // 14. the models lost (g_mlost: the game reloaded the phone), still g_active and g_inapp: released, nothing taken
    //     until they're back (phoned resets: g_mlost 0, models being made again), then a fresh BEGIN works
    r0 = owned_link.releases[1]; s0 = owned_link.submits[1];
    g_mlost = 1; run(0.01);
    CHECK(!stage_used() && owned_link.releases[1] == r0 + 1 && !owned_link.held[1], "models lost: released: %d", owned_link.releases[1] - r0);
    ap[1].noapp = 0; raw_begin(1, "beta", 0x2224, ows_client_gen(&ap[1].c) + 20); run(0.03);
    CHECK(ap[1].noapp == 1 && !stage_used(), "while lost: NOAPP %d", ap[1].noapp);
    g_mlost = 0; g_models = 0; run(0.02);
    ap[1].noapp = 0; raw_begin(1, "beta", 0x2224, ows_client_gen(&ap[1].c) + 21); run(0.03);
    CHECK(ap[1].noapp == 1 && !stage_used(), "models not back yet: NOAPP %d", ap[1].noapp);
    g_models = 1; run(0.02);
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    CHECK(ows_client_ready(&ap[1].c) && owned_link.submits[1] == s0 + 1, "fresh after the models: %d", ows_client_state(&ap[1].c));

    // 15. phoned stopping
    ows_client_begin(&ap[1].c, snap, T); run(0.5);
    owned_drop_all("phoned stopping");
    CHECK(!stage_used() && !owned_link.held[1] && !owned_link.held[2], "stopped: nothing held");

    CHECK(!owned_link.bad, "provider misuse: %d", owned_link.bad);
    printf("owned_host_link: stage memory %zu bytes (struct ows_host, allocated with the first provider)\n", sizeof(struct ows_host));
    if (fails) { printf("owned_host_link: %d failures (last log: %s)\n", fails, g_lastlog); return 1; }
    printf("owned_host_link: c ok\n");
    return 0;
}
