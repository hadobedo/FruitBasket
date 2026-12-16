// Driver for tests/rn_input_test.py: the real sdk/react-native/client.c on the desktop SDK (sdk/desktop/phone.c), with
// phone_pad_state answered by the real sdk/runtime/pad_input.h from phoned-like samples (one every 4 ms) and rn_render
// standing in for runtime.cpp: it logs each key it's handed and can be held up to play a slow render.
#define _GNU_SOURCE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "phone_desktop.h"
#include "pad_input.h"

static int fails;
static const char *scenario = "";
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL [%s] %s: ", scenario, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

// ---- rn_render (render worker) ----
static char keys[4096];          // keys handed to rn_render, space separated ("" ticks left out)
static atomic_int stall;         // 1: the next keyed render waits for 0
static atomic_int stalled;
static const char *keyboard_on;  // rn_render asks for the keyboard on this key
static const char *soon_on;      // the app sets frameSoon on this key (a "Loading" frame), clears it on the next
static int soon;
int rn_frame_soon(void) { return soon; }
int rn_render(const char *key, const char *text, unsigned char *out, char *msg, int n) {
    (void)text; (void)out;
    if (!*key && soon && strlen(keys) + 6 < sizeof keys) strcat(keys, "idle ");
    soon = *key && soon_on && !strcmp(key, soon_on);
    if (!*key) return 2;
    if (strlen(keys) + strlen(key) + 2 < sizeof keys) { strcat(keys, key); strcat(keys, " "); }
    if (atomic_load(&stall)) {
        atomic_store(&stalled, 1);
        while (atomic_load(&stall)) usleep(1000);
        atomic_store(&stalled, 0);
    }
    if (keyboard_on && !strcmp(key, keyboard_on)) {
        snprintf(msg, (size_t)n, "draft");
        return 1;
    }
    return 0;
}

// ---- phoned's pad feed ----
static struct fb_pad_input pad;
static uint16_t held_now;
static uint32_t seq;
int phone_pad_state(uint16_t *held, uint16_t *pressed) {
    if (!phone_live_picture_visible()) { *held = *pressed = pad.pressed = 0; return 0; }
    return fb_pad_take(&pad, phone_now(), held, pressed);
}

// one 16 ms app tick, with phoned's samples (every 4 ms) before it
static void step(void) {
    for (int i = 0; i < 4; i++) fb_pad_receive(&pad, ++seq, 1, held_now, phone_now() + i * .004);
    desktop_advance(16);
    if (!atomic_load(&stall)) CHECK(desktop_wait_jobs(5000) == 0, "worker idle");
}
static void run(double s) { for (int n = (int)(s / .016 + .5); n--;) step(); }
static void hold(uint16_t b, double s) { held_now = b; run(s); }
static void tap(uint16_t b) { hold(b, .048); hold(0, .1); }
static void expect(const char *want) {
    CHECK(!strcmp(keys, want), "keys \"%s\", want \"%s\"", keys, want);
    printf("%-28s %s\n", scenario, *keys ? keys : "(none)");
    *keys = 0;
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE | PH_CAP_PAD);
    desktop_start();

    scenario = "open";
    desktop_phone(1, 1, 1);
    run(.3);
    expect("open ");

    scenario = "taps";
    tap(PHONE_PAD_CROSS);
    tap(PHONE_PAD_RIGHT);
    tap(PHONE_PAD_LEFT);
    tap(PHONE_PAD_SQUARE);
    tap(PHONE_PAD_TRIANGLE);
    tap(PHONE_PAD_L3);
    tap(PHONE_PAD_R3);
    tap(PHONE_PAD_L2);
    tap(PHONE_PAD_R2);
#ifdef RN_PAGING
    tap(PHONE_PAD_L1);
    tap(PHONE_PAD_R1);
    expect("cross right left square triangle l3 r3 l2 r2 pageUp pageDown ");
#else
    tap(PHONE_PAD_L1);
    tap(PHONE_PAD_R1);
    expect("cross right left square triangle l3 r3 l2 r2 l1 r1 ");
#endif

    scenario = "game's buttons";
    tap(PHONE_PAD_CIRCLE);
    tap(PHONE_PAD_OPTIONS);
    expect("");

    scenario = "held Cross";
    hold(PHONE_PAD_CROSS, 2);
    hold(0, .2);
    expect("cross ");

    scenario = "held Down";
    hold(PHONE_PAD_DOWN, 1);
    hold(0, .3);
    int downs = 0, fasts = 0;   // (downs counts fastDown too)
    for (char *p = keys; (p = strstr(p, "own ")); p += 4) downs++;
    for (char *p = keys; (p = strstr(p, "fastDown")); p++) fasts++;
#ifdef RN_PAGING
    CHECK(downs >= 6 && downs <= 10 && fasts >= 1 && !strncmp(keys, "down down", 9), "down then fast: %s", keys);
#else
    CHECK(downs >= 6 && downs <= 7 && !fasts, "about .34 s then every .115 s: %s", keys);
#endif
    CHECK(!strstr(keys, "up"), "only Down");
    printf("%-28s %s\n", scenario, keys);
    *keys = 0;

    scenario = "slow render";
    atomic_store(&stall, 1);
    tap(PHONE_PAD_UP);
    for (int i = 0; i < 2000 && !atomic_load(&stalled); i++) usleep(1000);
    CHECK(atomic_load(&stalled), "the render is held up");
    tap(PHONE_PAD_LEFT);
    tap(PHONE_PAD_CROSS);
    tap(PHONE_PAD_LEFT);   // pressed twice while busy: one Left (pad_input.h latches a press, not a count)
    atomic_store(&stall, 0);
    CHECK(desktop_wait_jobs(5000) == 0, "worker idle");
    run(.3);
    expect("up left cross ");

    scenario = "keyboard";
    keyboard_on = "cross";
    tap(PHONE_PAD_CROSS);
    CHECK(desktop_keyboard() != NULL, "the keyboard is up");
    held_now = PHONE_PAD_CROSS;   // Cross confirms the keyboard and is still down when it closes
    run(.1);
    desktop_keyboard_finish(PHONE_TEXT_OK, "hello");
    hold(PHONE_PAD_CROSS | PHONE_PAD_DOWN, 1);
    expect("cross draft ");
    hold(PHONE_PAD_DOWN, .2);
    hold(0, .2);
    tap(PHONE_PAD_CROSS);
    CHECK(desktop_keyboard() != NULL, "the keyboard is up again");
    desktop_keyboard_finish(PHONE_TEXT_CANCELLED, NULL);
    run(.2);
    keyboard_on = NULL;
    tap(PHONE_PAD_DOWN);
    expect("cross cancel down ");

    // frameSoon: the frame after a "Loading" one comes on the next tick, once, not after the idle wait
    // (3 s with RN_PAGING, .1 s without).
    scenario = "frame soon";
    soon_on = "right";
    tap(PHONE_PAD_RIGHT);
    expect("right idle ");
    tap(PHONE_PAD_LEFT);
    run(.5);
    expect("left ");
    soon_on = NULL;

    scenario = "close and open";
    hold(PHONE_PAD_DOWN, .1);
    desktop_phone(1, 1, 0);
    run(.3);
    desktop_phone(1, 1, 1);
    hold(0, .3);
    tap(PHONE_PAD_CROSS);
    CHECK(!strncmp(keys, "down ", 5) && strstr(keys, "open cross "), "open, then Cross: %s", keys);
    printf("%-28s %s\n", scenario, keys);
    *keys = 0;

    desktop_stop();
    printf("failures %d\n", fails);
    return fails != 0;
}
