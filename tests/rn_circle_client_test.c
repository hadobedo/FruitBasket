// Driver for tests/rn_circle_test.py: the real sdk/react-native/client.c, built with a layout that has
// screen(app, circle=True) (INT_CIRCLE_APP), on the desktop SDK. phone_pad_state is answered by the real
// sdk/runtime/pad_input.h from phoned-like samples, rn_render stands in for runtime.cpp with a tiny app (a stack of
// screens: Right opens one, Left and Circle go back one), and the game is modelled: it applies the app's ints a little
// late, and on a Circle press with page 0's back on (INT_CIRCLE_APP == 0) it leaves the app (the phone's home screen).
#define _GNU_SOURCE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "app_gen.h"
#include "phone_desktop.h"
#include "pad_input.h"

#ifndef INT_CIRCLE_APP
#error "build with the circle=True layout"
#endif

static int fails;
static const char *scenario = "";
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL [%s] %s: ", scenario, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

// ---- the app (render worker) ----
static char keys[4096];          // keys handed to rn_render, space separated ("" ticks left out)
static atomic_int depth;         // screens open above the top one
static atomic_int never;         // 1: an app that never sets circleBack
static atomic_int stall;         // 1: the next keyed render waits for 0
static atomic_int stalled;
static atomic_int fail_next;     // 1: the next keyed render fails
static const char *keyboard_on;  // the render asks for the keyboard on this key
static int circle_back;          // the app's circleBack after its last render
int rn_circle_back(void) { return circle_back; }
int rn_render(const char *key, const char *text, unsigned char *out, char *msg, int n) {
    (void)text; (void)out;
    if (!*key) return 2;
    if (strlen(keys) + strlen(key) + 2 < sizeof keys) { strcat(keys, key); strcat(keys, " "); }
    if (atomic_load(&stall)) {
        atomic_store(&stalled, 1);
        while (atomic_load(&stall)) usleep(1000);
        atomic_store(&stalled, 0);
    }
    if (atomic_exchange(&fail_next, 0)) { snprintf(msg, (size_t)n, "broken"); return -1; }
    int d = atomic_load(&depth);
    if (!strcmp(key, "right")) d++;
    else if (!strcmp(key, "left") && d) d--;
    else if (!strcmp(key, "circle")) {
        // as the T3 reader: Circle only when circleBack was set, else it changes nothing
        if (circle_back && d) d--;
        else strcat(keys, "(ignored) ");
    }
    atomic_store(&depth, d);
    circle_back = !atomic_load(&never) && d > 0;
    if (keyboard_on && !strcmp(key, keyboard_on)) {
        snprintf(msg, (size_t)n, "draft");
        return 1;
    }
    return 0;
}

// ---- phoned's pad feed and the game ----
static struct fb_pad_input pad;
static uint16_t held_now, held_before;
static uint32_t seq;
static int32_t applied[3];       // INT_CIRCLE_APP as the game sees it: two ticks late
static int exits, shown = 1;
int phone_pad_state(uint16_t *held, uint16_t *pressed) {
    if (!phone_live_picture_visible()) { *held = *pressed = pad.pressed = 0; return 0; }
    return fb_pad_take(&pad, phone_now(), held, pressed);
}
static int32_t game_int(void) { return applied[0]; }

// one 16 ms tick: phoned's samples (every 4 ms), the game (Circle's back, the app's ints), then the app
static void step(void) {
    int edge = (held_now & PHONE_PAD_CIRCLE) && !(held_before & PHONE_PAD_CIRCLE);
    held_before = held_now;
    if (edge && shown && game_int() == 0) {   // page 0's back: leave for the phone's home screen
        exits++;
        shown = 0;
        desktop_phone(1, 1, 0);
        strcat(keys, "EXIT ");
    }
    for (int i = 0; i < 4; i++) fb_pad_receive(&pad, ++seq, shown, shown ? held_now : 0, phone_now() + i * .004);
    desktop_advance(16);
    applied[0] = applied[1]; applied[1] = applied[2]; applied[2] = desktop_screen()->ints[INT_CIRCLE_APP];
    if (!atomic_load(&stall)) CHECK(desktop_wait_jobs(5000) == 0, "worker idle");
}
static void run(double s) { for (int n = (int)(s / .016 + .5); n--;) step(); }
static void hold(uint16_t b, double s) { held_now = b; run(s); }
static void tap(uint16_t b) { hold(b, .048); hold(0, .3); }
static void reopen(void) { shown = 1; desktop_phone(1, 1, 1); run(.4); }
static int owned(void) { return desktop_screen()->ints[INT_CIRCLE_APP]; }
static void expect(const char *want) {
    CHECK(!strcmp(keys, want), "keys \"%s\", want \"%s\"", keys, want);
    printf("%-28s %s\n", scenario, *keys ? keys : "(none)");
    *keys = 0;
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE | PH_CAP_PAD);
    desktop_start();

    scenario = "open at the top";
    desktop_phone(1, 1, 1);
    run(.4);
    CHECK(owned() == 0, "Circle is the game's at the top");
    expect("open ");

    scenario = "Circle at the top";
    tap(PHONE_PAD_CIRCLE);
    CHECK(exits == 1 && owned() == 0, "left the app once");
    expect("EXIT ");
    reopen();
    expect("open ");

    scenario = "Circle one step back";
    tap(PHONE_PAD_RIGHT);
    tap(PHONE_PAD_RIGHT);
    CHECK(owned() == 1 && depth == 2, "two screens in, Circle is the app's");
    tap(PHONE_PAD_CIRCLE);
    CHECK(depth == 1 && owned() == 1 && exits == 1, "one back, still the app's");
    tap(PHONE_PAD_CIRCLE);
    CHECK(depth == 0 && owned() == 0 && exits == 1, "at the top, the game's again");
    tap(PHONE_PAD_CIRCLE);
    CHECK(exits == 2, "then Circle leaves");
    expect("right right circle circle EXIT ");
    reopen();
    *keys = 0;

    scenario = "Left still goes back";
    tap(PHONE_PAD_RIGHT);
    tap(PHONE_PAD_LEFT);
    CHECK(depth == 0 && owned() == 0, "Left back to the top gives Circle back");
    expect("right left ");

    scenario = "held Circle";
    tap(PHONE_PAD_RIGHT);
    tap(PHONE_PAD_RIGHT);
    hold(PHONE_PAD_CIRCLE, 1.5);
    CHECK(depth == 1 && exits == 2, "one step for a long hold: %d", depth);
    hold(0, .3);
    hold(PHONE_PAD_CIRCLE, 1.5);
    CHECK(depth == 0 && exits == 2, "the hold that reached the top doesn't leave");
    CHECK(owned() == 1, "still the app's while Circle is down");
    hold(0, .3);
    CHECK(owned() == 0 && exits == 2, "the game's after the release, without leaving");
    tap(PHONE_PAD_CIRCLE);
    CHECK(exits == 3, "the next press leaves");
    expect("right right circle circle EXIT ");
    reopen();
    *keys = 0;

    // Circle pressed n ticks after Right: early on the game may still have its back on (it leaves), later the press
    // is the app's (back), in between it's dropped. Never both.
    scenario = "Circle right after Right";
    for (int n = 0; n < 16; n++) {
        int e = exits;
        hold(PHONE_PAD_RIGHT, .032);
        hold(0, .016 * n);
        hold(PHONE_PAD_CIRCLE, .048);
        hold(0, .3);
        int left = exits > e, back = depth == 0;
        CHECK(!(left && back), "%d ticks: left the app and went back", n);
        printf("%-28s %2d ticks: %s\n", scenario, n, left ? "left" : back ? "back" : "dropped");
        if (left) reopen();
        while (depth) tap(PHONE_PAD_LEFT);
        *keys = 0;
    }

    scenario = "slow render";
    int before = exits;
    tap(PHONE_PAD_RIGHT);
    atomic_store(&stall, 1);
    tap(PHONE_PAD_UP);
    for (int i = 0; i < 2000 && !atomic_load(&stalled); i++) usleep(1000);
    CHECK(atomic_load(&stalled), "the render is held up");
    tap(PHONE_PAD_CIRCLE);   // in time: the app's, after the render
    atomic_store(&stall, 0);
    CHECK(desktop_wait_jobs(5000) == 0, "worker idle");
    run(.3);
    CHECK(depth == 0 && owned() == 0 && exits == before, "went back after the slow render");
    expect("right up circle ");

    scenario = "stuck render";
    before = exits;
    tap(PHONE_PAD_RIGHT);
    atomic_store(&stall, 1);
    tap(PHONE_PAD_UP);
    for (int i = 0; i < 2000 && !atomic_load(&stalled); i++) usleep(1000);
    run(2.2);
    CHECK(owned() == 0, "a stuck render gives Circle back");
    tap(PHONE_PAD_CIRCLE);
    CHECK(exits == before + 1, "so Circle still leaves");
    atomic_store(&stall, 0);
    CHECK(desktop_wait_jobs(5000) == 0, "worker idle");
    run(.3);
    expect("right up EXIT ");
    reopen();
    CHECK(owned() == 1 && depth == 1, "back on screen one step in: the app's again");
    tap(PHONE_PAD_LEFT);
    *keys = 0;

    scenario = "hidden one step in";
    tap(PHONE_PAD_RIGHT);
    CHECK(owned() == 1, "the app's");
    shown = 0;
    desktop_phone(1, 1, 0);
    run(.2);
    CHECK(owned() == 0, "hidden: the game's");
    reopen();
    CHECK(owned() == 1, "back on screen: the app's after the open render");
    tap(PHONE_PAD_CIRCLE);
    CHECK(depth == 0 && owned() == 0, "and Circle goes back");
    expect("right open circle ");

    scenario = "keyboard cancelled";
    before = exits;
    keyboard_on = "right";
    tap(PHONE_PAD_RIGHT);
    CHECK(desktop_keyboard() != NULL, "the keyboard is up");
    held_now = PHONE_PAD_CIRCLE;   // Circle cancels the keyboard (the game's) and is still down when it closes
    run(.1);
    desktop_keyboard_finish(PHONE_TEXT_CANCELLED, NULL);
    hold(PHONE_PAD_CIRCLE, .6);
    hold(0, .3);
    keyboard_on = NULL;
    CHECK(depth == 1 && exits == before, "the Circle that closed the keyboard does nothing more");
    tap(PHONE_PAD_CIRCLE);
    CHECK(depth == 0 && exits == before, "the next one goes back");
    expect("right cancel circle ");

    scenario = "app without circleBack";
    before = exits;
    atomic_store(&never, 1);
    tap(PHONE_PAD_RIGHT);
    CHECK(owned() == 0, "never the app's");
    tap(PHONE_PAD_CIRCLE);
    CHECK(exits == before + 1 && depth == 1, "Circle leaves as before");
    expect("right EXIT ");
    reopen();
    tap(PHONE_PAD_LEFT);
    atomic_store(&never, 0);
    before = exits;
    *keys = 0;

    scenario = "failed";
    tap(PHONE_PAD_RIGHT);
    atomic_store(&fail_next, 1);
    tap(PHONE_PAD_DOWN);
    run(.2);
    CHECK(owned() == 0, "a failed app gives Circle back");
    tap(PHONE_PAD_CIRCLE);
    CHECK(exits == before + 1, "so Circle leaves");
    expect("right down EXIT ");

    desktop_stop();
    printf("failures %d\n", fails);
    return fails != 0;
}
