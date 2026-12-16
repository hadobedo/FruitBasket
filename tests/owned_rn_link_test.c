// Driver for tests/owned_rn_link_test.py: the real sdk/react-native/client.c built with RN_SETTLE and
// owned_rn_link_provider.h (the real owned_link.h, owned.h, settle.h) on the desktop SDK (sdk/desktop/phone.c). The
// phone_owned.h calls are answered here the way sdk/runtime/client.c answers them, by the real
// owned_surface_client.h talking to the real owned_surface_host.h in this process (queued, never re-entrant), with a
// host provider that keeps the bytes it was given and confirms them some ticks later.
//
// Checked after every tick: INT_OWNED_READY is 0 or 0xFF (never part of a generation); at 0xFF the host provider has
// confirmed every tile of the client's current generation and those bytes are the snapshot of the picture on screen
// (no stale or mixed tiles); the names are bound. argv[1]: "owned" (host with PH_CAP_OWNED) or "old" (without).
#define _GNU_SOURCE
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "owned_surface_client.h"
#include "owned_surface_host.h"
#include "owned_link.h"

#define SQ 65536
#define HD_BYTES (384 * 640)
static const int name_text[8] = {TXT_FRUITBASKET_S0, TXT_FRUITBASKET_S1, TXT_FRUITBASKET_S2, TXT_FRUITBASKET_S3,
                                 TXT_FRUITBASKET_S4, TXT_FRUITBASKET_S5, TXT_FRUITBASKET_S6, TXT_FRUITBASKET_S7};

static int fails;
static const char *scenario = "";
static double now_s;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %.2f [%s] %s: ", now_s, scenario, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
#define R(...) do { printf(__VA_ARGS__); putchar('\n'); fflush(stdout); } while (0)

// ---- the paint (stands in for runtime.cpp): version v's picture and snapshot ----
static atomic_uint painted;       // the version rn_render last painted (render worker)
static unsigned version;          // render worker only
static atomic_int want_update;
static atomic_uint squares_encoded;
static void square_of(unsigned v, int k, uint8_t *out) {
    uint64_t x = 0x9E3779B97F4A7C15ull * (v * 8u + (unsigned)k + 1);
    for (size_t i = 0; i < SQ; i += 8) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; memcpy(out + i, &x, 8); }
    uint64_t id = (uint64_t)v << 8 | (unsigned)k;
    memcpy(out, &id, 8);
}
int rn_render(const char *key, const char *text, unsigned char *out, char *msg, int n) {
    (void)text; (void)msg; (void)n;
    if (!strcmp(key, "up") || !strcmp(key, "down")) version++;
    else if (!*key && atomic_exchange(&want_update, 0)) version++;
    else if (strcmp(key, "open")) return 2;   // (nothing new)
    atomic_store(&painted, version);
    memset(out, (int)(version * 37 + 1), HD_BYTES);
    memcpy(out, &version, sizeof version);
    return 0;
}
void rn_snapshot_square(unsigned char *out, int k) {
    atomic_fetch_add(&squares_encoded, 1);
    square_of(atomic_load(&painted), k, out);
}
static uint16_t pad_next;
int phone_pad_state(uint16_t *held, uint16_t *pressed) {
    if (held) *held = 0;
    if (pressed) *pressed = pad_next;
    pad_next = 0;
    return 1;
}

// ---- the host: owned_surface_host.h and a provider that keeps what it was given ----
static struct ows_host oh;
static struct ows_client oc;
static int host_owned = 1, registered = 1;
static uint32_t token = 0x1234;
static struct {
    int delay, lose, refuse;   // ticks to confirm; lose: poll says lost; refuse: submit refused
    int lose_at;               // the tick lose was set (the app hears of it one tick later, as over UDP)
    int ticks, holding, stage, submits, releases, confirms;
    uint32_t gen; int confirm_at;
    const uint8_t *bytes;
} P;
static int pv_submit(void *ctx, int stage, const char *slug, uint32_t gen, const uint8_t *tiles) {
    (void)ctx; (void)slug;
    if (P.refuse) return -1;
    CHECK(!P.holding || P.stage != stage, "a stage submitted twice without a release");
    P.holding = 1; P.stage = stage; P.gen = gen; P.bytes = tiles; P.confirm_at = P.ticks + P.delay; P.submits++;
    return OWS_P_OK;
}
static int pv_poll(void *ctx, int stage, uint32_t gen) {
    (void)ctx;
    if (!P.holding || stage != P.stage || gen != P.gen) return -1;
    if (P.lose) return -1;
    if (P.ticks >= P.confirm_at) { P.confirms++; return OWS_ALL; }
    return 0;
}
static void pv_release(void *ctx, int stage, uint32_t gen) {
    (void)ctx;
    if (P.holding && stage == P.stage && gen == P.gen) { P.holding = 0; P.bytes = NULL; }
    P.releases++;
}
static const struct ows_provider pv = {pv_submit, pv_poll, pv_release, NULL};
static int app_ok(void *ctx, const char *slug, uint32_t tok) { (void)ctx; return registered && tok == token && !strcmp(slug, "rnlink"); }

// host -> app datagrams wait in a queue (delivered before the next tick, like rx() in client.c)
#define QN 512
static struct { size_t n; uint8_t b[sizeof(struct ph_own_status)]; } q[QN];
static int qn, wire_sends;
static void host_reply(void *ctx, const struct sockaddr_in *to, const void *m, size_t n) {
    (void)ctx; (void)to;
    if (qn < QN && n <= sizeof q[0].b) { memcpy(q[qn].b, m, n); q[qn++].n = n; }
}
static int app_send(void *ctx, const void *m, size_t n) {   // app -> host (owned_tx in client.c)
    (void)ctx;
    if (!registered || !host_owned) return -1;
    wire_sends++;
    struct sockaddr_in from = {0};
    ows_host_receive(&oh, m, n, &from, phone_now());
    return 0;
}

// ---- phone_owned.h, as sdk/runtime/client.c answers it ----
static uint32_t own_id; static int own_why, submits_ok, submits_refused;
static int po_supported(void) { return registered && host_owned && oc.token == token && (oc.caps & PH_CAP_OWNED); }
static int po_submit(const void *tiles, size_t size) {
    if (!tiles || size != OWS_BYTES) return -3;
    if (!registered || oc.token != token) { submits_refused++; return -2; }
    if (!po_supported()) { submits_refused++; return -1; }
    if (phone_shown() != 1) { submits_refused++; return -4; }
    int s = oc.state;
    if ((s == OWS_SENDING || s == OWS_WAITING || s == OWS_READY) && !memcmp(oc.tiles, tiles, OWS_BYTES)) return (int)own_id;
    int64_t r = ows_client_begin(&oc, tiles, phone_now());
    if (r < 0) return (int)r;
    own_id++; own_why = 0; submits_ok++;
    return (int)own_id;
}
static int po_ready(uint32_t id) { return id && id == own_id && po_supported() && phone_shown() == 1 && ows_client_ready(&oc); }
static void po_cancel(void) { if (oc.state != OWS_IDLE && oc.state != OWS_CANCELLING) own_why = 1; ows_client_close(&oc, phone_now()); }
static int po_going(uint32_t id, int *why, int32_t *code) {
    if (why) *why = own_why;
    if (code) *code = oc.code;
    return id == own_id && (oc.state == OWS_SENDING || oc.state == OWS_WAITING || oc.state == OWS_READY);
}
static const struct owned_link_ops ops = {po_supported, po_submit, po_ready, po_cancel, po_going};
const struct owned_link_ops *orl_ops(void) { return &ops; }
static void identity(void) {
    ows_client_identity(&oc, "rnlink", token, host_owned ? PH_CAP_OWNED : 0, registered, phone_now());
}

// ---- stepping, checks every tick ----
static unsigned mask_ever, partial, shows, hd_changes, last_hd = ~0u;
static int prev_mask;
static unsigned mask_now(void) { return (unsigned)desktop_screen()->ints[INT_OWNED_READY]; }
static int displayed(unsigned *v) {
    const struct desktop_screen *s = desktop_screen();
    if (!s->pictures[PIC_CANVAS].data) return 0;
    memcpy(v, s->pictures[PIC_CANVAS].data, sizeof *v);
    return 1;
}
static void check_tick(void) {
    const struct desktop_screen *s = desktop_screen();
    unsigned mask = mask_now(), v = 0;
    int have = displayed(&v);
    mask_ever |= mask;
    if (mask != 0 && mask != 0xFF) { partial++; CHECK(0, "mask %02x: part of a generation", mask); }
    if (have && v != last_hd) {
        if (last_hd != ~0u) { hd_changes++; CHECK(mask == 0, "a new picture under the squares (mask %02x)", mask); }
        last_hd = v;
    }
    if (mask == 0xFF) {
        if (prev_mask != 0xFF) shows++;
        CHECK(have, "squares without pictures");
        // (a loss reaches the app a tick later, as over UDP: the host's own picture is the host's to drop)
        CHECK((P.holding && P.ticks >= P.confirm_at && !P.lose) || (P.lose && P.ticks <= P.lose_at + 1),
              "squares up without the provider's confirmation");
        CHECK(oc.state == OWS_READY && oc.gen == P.gen, "squares up for gen %u, provider has %u", oc.gen, P.gen);
        static uint8_t sq[SQ];
        for (int k = 0; k < 8 && P.bytes; k++) {
            square_of(v, k, sq);
            if (memcmp(sq, P.bytes + (size_t)k * SQ, SQ)) { CHECK(0, "tile %d isn't the picture on screen's (v %u)", k, v); break; }
            char name[24]; snprintf(name, sizeof name, "fruitbasket_s%d", k);
            CHECK(!strcmp(s->texts[name_text[k]], name), "bit %d without its name", k);
        }
    }
    prev_mask = (int)mask;
}
static void step(void) {
    now_s += .02;
    for (int i = 0; i < qn; i++) ows_client_receive(&oc, q[i].b, q[i].n, phone_now());   // rx
    qn = 0;
    desktop_advance(20);                       // app_tick
    CHECK(desktop_wait_jobs(20000) == 0, "worker idle");
    ows_client_tick(&oc, phone_now());         // client.c: owned_tick once per loop
    P.ticks++;
    ows_host_tick(&oh, phone_now());           // phoned's loop
    check_tick();
}
static void run(double s) { for (int n = (int)(s * 50 + .5); n--;) step(); }
static int until_mask(unsigned m, double limit) {
    for (int n = 0; n < limit * 50; n++) { if (mask_now() == m) return 1; step(); }
    return mask_now() == m;
}
static void press(uint16_t b) { pad_next = b; step(); }

static int old_host(void) {
    scenario = "old-host";
    desktop_phone(1, 1, 1);
    run(4);
    for (int i = 0; i < 6; i++) { press(PHONE_PAD_DOWN); run(1.5); }
    atomic_store(&want_update, 1);
    run(3);
    R("old host: %u squares encoded, %d submits, %d on the wire, ready bits ever %02x, %u picture changes",
      atomic_load(&squares_encoded), submits_ok + submits_refused, wire_sends, mask_ever, hd_changes);
    CHECK(atomic_load(&squares_encoded) == 0 && submits_ok + submits_refused == 0 && wire_sends == 0 && mask_ever == 0,
          "no snapshot work without the host's support");
    CHECK(hd_changes >= 7, "the 384 x 640 pictures stay live");
    desktop_stop();
    R("failures %d", fails);
    return fails ? 1 : 0;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    int owned = argc > 1 && !strcmp(argv[1], "owned");
    host_owned = owned;
    ows_host_init(&oh, owned ? &pv : NULL, app_ok, host_reply, NULL);
    ows_client_init(&oc, app_send, NULL);
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE | PH_CAP_COMMIT_64K | PH_CAP_PAD);
    identity();
    desktop_start();
    if (!owned) return old_host();

    P.delay = 5;
    // 1. open, then quiet: one whole snapshot goes, and shows once the host confirmed all of it
    scenario = "1-idle";
    desktop_phone(1, 1, 1);
    CHECK(until_mask(0xFF, 6), "shows after opening");
    R("1 idle: shown, %d submits, %d provider submits", submits_ok, P.submits);

    // 2. input: back to the pictures in the same tick, then a new snapshot of the new picture
    scenario = "2-input";
    press(PHONE_PAD_DOWN);
    CHECK(mask_now() == 0, "input clears the mask at once");
    CHECK(until_mask(0xFF, 6), "shows again after input");

    // 3. a picture change without input
    scenario = "3-update";
    atomic_store(&want_update, 1);
    for (int n = 0; n < 50 && mask_now() == 0xFF; n++) step();
    CHECK(mask_now() == 0, "a new picture clears the mask");
    CHECK(until_mask(0xFF, 6), "shows again after an update");

    // 4. input while a snapshot is still with the provider: the old generation never shows
    scenario = "4-cancel-in-flight";
    P.delay = 60;
    press(PHONE_PAD_DOWN);
    int subs = P.submits;
    for (int n = 0; n < 200 && P.submits == subs; n++) step();
    CHECK(P.submits > subs, "a snapshot reached the provider");
    uint32_t stale_gen = P.gen;
    press(PHONE_PAD_UP);
    P.delay = 5;
    CHECK(until_mask(0xFF, 8), "the newer snapshot shows");
    CHECK(oc.gen != stale_gen, "a newer generation shows (%u)", oc.gen);

    // 5. the host loses it: the pictures at once, then the same frame again
    scenario = "5-lost";
    unsigned v_before = last_hd;
    P.lose = 1; P.lose_at = P.ticks;
    step(); step();
    CHECK(mask_now() == 0, "a loss clears the mask");
    P.lose = 0;
    CHECK(until_mask(0xFF, 12), "shows again after a loss");
    CHECK(last_hd == v_before, "the same picture");

    // 6. a refusing host: the pictures stay, nothing shows, the app keeps working
    scenario = "6-refused";
    P.refuse = 1;
    press(PHONE_PAD_DOWN);
    run(6);
    CHECK(mask_now() == 0 && shows > 0, "refused: no squares");
    unsigned hd = hd_changes;
    press(PHONE_PAD_DOWN);
    run(.5);
    CHECK(hd_changes > hd, "the pictures stay live");
    P.refuse = 0;
    press(PHONE_PAD_UP);
    CHECK(until_mask(0xFF, 20), "shows once the host takes it again");

    // 7. the phone closes: the squares go, the host's stage is cancelled and released
    scenario = "7-close";
    desktop_phone(1, 1, 0);
    step();
    CHECK(mask_now() == 0, "closing clears the mask");
    run(1);
    CHECK(!P.holding && (oc.state == OWS_IDLE || oc.state == OWS_FAILED), "released after closing (client %d)", oc.state);
    desktop_phone(1, 1, 1);
    CHECK(until_mask(0xFF, 6), "shows again after reopening");

    // 8. the host stops taking snapshots (an older phoned after a restart): the pictures, and no more snapshot work
    scenario = "8-cap-lost";
    host_owned = 0;
    identity();
    run(.5);
    CHECK(mask_now() == 0, "no cap: no squares");
    unsigned enc = atomic_load(&squares_encoded);
    press(PHONE_PAD_DOWN);
    run(4);
    CHECK(atomic_load(&squares_encoded) == enc, "no snapshots without the cap");
    host_owned = 1;
    token++;
    identity();
    press(PHONE_PAD_DOWN);
    CHECK(until_mask(0xFF, 6), "shows again with the cap back");

    R("owned: %u shows, %d app submits (%d refused), %d provider submits, %d releases, %u squares encoded, partial masks %u",
      shows, submits_ok, submits_refused, P.submits, P.releases, atomic_load(&squares_encoded), partial);
    desktop_stop();
    R("failures %d", fails);
    return fails ? 1 : 0;
}
