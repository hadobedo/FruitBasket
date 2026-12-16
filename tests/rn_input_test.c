// Driver for tests/rn_input_test.py: sdk/react-native/input.h and keys.h on their own, and fed through the real
// sdk/runtime/pad_input.h the way phoned's samples reach an app (a sample every 4 ms, the app polling every tick).
#include <stdio.h>
#include <string.h>
#include "pad_input.h"
#include "input.h"
#include "keys.h"

static int fails;
static const char *scenario = "";
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL [%s] %s: ", scenario, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static const char *const legacy[] = {"open", "up", "down", "left", "right", "draft", "cancel", "failed",
                                     "pageUp", "pageDown", "fastUp", "fastDown"};
static int is_legacy(const char *k) {
    for (unsigned i = 0; i < sizeof legacy / sizeof *legacy; i++)
        if (!strcmp(k, legacy[i])) return 1;
    return 0;
}
static int same(const char *a, const char *b) { return a == b || (a && b && !strcmp(a, b)); }

// One poll: a press latched since the last one (pressed) and the buttons down now (held).
static const char *poll(struct rn_input *in, double now, uint16_t held, uint16_t pressed) {
    return rn_input_key(in, now, 1, held, pressed);
}
static struct rn_input fresh_input(int paging) {
    struct rn_input in = {.paging = paging};
    rn_input_reset(&in, 0);
    return in;
}

// Keys delivered while `held` stays down for `seconds` after its press, polling every `tick`.
static int hold(struct rn_input *in, double *now, uint16_t bit, double seconds, double tick, const char *want,
                const char *fast, int *fasts) {
    int n = 0;
    const char *k = poll(in, *now, bit, bit);
    CHECK(same(k, want), "press gives %s, got %s", want, k ? k : "-");
    n += !!k;
    for (double end = *now + seconds; (*now += tick) < end;) {
        k = poll(in, *now, bit, 0);
        if (!k) continue;
        if (fast && !strcmp(k, fast)) { (*fasts)++; n++; continue; }
        CHECK(same(k, want), "hold gives %s, got %s", want, k);
        n++;
    }
    *now += tick;
    k = poll(in, *now, 0, 0);
    CHECK(!k, "release gives nothing, got %s", k ? k : "-");
    for (int i = 0; i < 40; i++) {
        *now += tick;
        k = poll(in, *now, 0, 0);
        CHECK(!k, "nothing after release, got %s", k);
    }
    return n;
}

static void mapping(void) {
    scenario = "mapping";
    uint16_t mapped = rn_pad_mapped();
    CHECK(!(mapped & (PHONE_PAD_CIRCLE | PHONE_PAD_OPTIONS | 0x0001)), "Circle, Options and bit 0 stay unmapped");
    int raw_seen[RN_RAW_KEYS] = {0};
    for (int paging = 0; paging < 2; paging++)
        for (int bit = 0; bit < 16; bit++) {
            uint16_t b = (uint16_t)(1u << bit);
            struct rn_input in = fresh_input(paging);
            const char *k = poll(&in, 1, 0, b);
            if (!(mapped & b)) { CHECK(!k, "bit %04x unmapped, got %s", b, k ? k : "-"); continue; }
            CHECK(k != NULL, "bit %04x mapped", b);
            if (!k) continue;
            CHECK(!poll(&in, 1.02, 0, 0), "bit %04x: one key per press", b);
            CHECK(is_legacy(k) != rn_key_raw(k), "%s: either always delivered or opt-in", k);
            for (int i = 0; i < RN_RAW_KEYS; i++) raw_seen[i] |= !strcmp(k, rn_raw_keys[i]);
            CHECK(same(rn_app_key(k, RN_PAD_ALL), k), "%s: opted-in apps get it as is", k);
            const char *cross_only = rn_app_key(k, RN_PAD_CROSS);
            if (!strcmp(k, "cross")) CHECK(same(cross_only, "cross"), "padCross: Cross as itself");
            else if (rn_key_raw(k)) CHECK(!cross_only, "padCross: %s stays away", k);
            else CHECK(same(cross_only, k), "padCross: %s unchanged", k);
            const char *def = rn_app_key(k, 0);
            if (!strcmp(k, "cross")) CHECK(same(def, "right"), "Cross works as Right by default");
            else if (rn_key_raw(k)) CHECK(!def, "%s stays away from apps that didn't opt in", k);
            else CHECK(same(def, k), "%s unchanged", k);
            if (b == PHONE_PAD_L1) CHECK(!strcmp(k, paging ? "pageUp" : "l1"), "L1 (paging %d): %s", paging, k);
            if (b == PHONE_PAD_R1) CHECK(!strcmp(k, paging ? "pageDown" : "r1"), "R1 (paging %d): %s", paging, k);
        }
    for (int i = 0; i < RN_RAW_KEYS; i++) CHECK(raw_seen[i], "%s comes from a button", rn_raw_keys[i]);
    for (unsigned i = 0; i < sizeof legacy / sizeof *legacy; i++)
        CHECK(same(rn_app_key(legacy[i], 0), legacy[i]) && same(rn_app_key(legacy[i], RN_PAD_ALL), legacy[i]) &&
              same(rn_app_key(legacy[i], RN_PAD_CROSS), legacy[i]), "%s", legacy[i]);
    CHECK(same(rn_app_key("", 0), ""), "the tick key");
    printf("mapping: %d buttons, %d opt-in keys\n", __builtin_popcount(mapped), RN_RAW_KEYS);
}

static void actions_held(void) {
    static const uint16_t actions[] = {PHONE_PAD_LEFT, PHONE_PAD_RIGHT, PHONE_PAD_CROSS, PHONE_PAD_SQUARE,
                                       PHONE_PAD_TRIANGLE, PHONE_PAD_L1, PHONE_PAD_R1, PHONE_PAD_L2, PHONE_PAD_R2,
                                       PHONE_PAD_L3, PHONE_PAD_R3};
    scenario = "held action";
    for (unsigned i = 0; i < sizeof actions / sizeof *actions; i++) {
        struct rn_input in = fresh_input(0);
        double now = 1;
        const char *want = poll(&(struct rn_input){0}, 0, 0, actions[i]);
        int n = hold(&in, &now, actions[i], 3, .016, want, NULL, NULL);
        CHECK(n == 1, "%s held 3 s: %d keys", want, n);
        n = hold(&in, &now, actions[i], .05, .016, want, NULL, NULL);
        CHECK(n == 1, "%s pressed again: %d keys", want, n);
    }
    printf("held actions: one key each\n");
}

static void navigation(void) {
    scenario = "repeat";
    struct rn_input in = fresh_input(0);
    double now = 1;
    int n = hold(&in, &now, PHONE_PAD_DOWN, 1, .01, "down", NULL, NULL);
    // press, then .34, .455, .57, .685, .80, .915
    CHECK(n == 7, "Down held 1 s: %d keys", n);
    n = hold(&in, &now, PHONE_PAD_UP, .2, .01, "up", NULL, NULL);
    CHECK(n == 1, "a short Up: %d keys", n);

    scenario = "fast";
    in = fresh_input(1);
    int fasts = 0;
    n = hold(&in, &now, PHONE_PAD_UP, 2, .01, "up", "fastUp", &fasts);
    CHECK(fasts >= 14 && fasts <= 17, "fastUp after .8 s, every .075 s: %d", fasts);
    CHECK(n - fasts == 5, "Up before fast: %d", n - fasts);

    scenario = "last arrow repeats";
    in = fresh_input(0);
    CHECK(same(poll(&in, now, PHONE_PAD_UP, PHONE_PAD_UP), "up"), "Up");
    now += .1;
    CHECK(same(poll(&in, now, PHONE_PAD_UP | PHONE_PAD_DOWN, PHONE_PAD_DOWN), "down"), "Down while Up is held");
    int ups = 0, downs = 0;
    for (int i = 0; i < 100; i++) {
        now += .01;
        const char *k = poll(&in, now, PHONE_PAD_UP | PHONE_PAD_DOWN, 0);
        ups += k && !strcmp(k, "up");
        downs += k && !strcmp(k, "down");
    }
    CHECK(!ups && downs >= 6, "only Down repeats: %d up, %d down", ups, downs);
    now += .01;
    CHECK(!poll(&in, now, PHONE_PAD_UP, 0), "letting go of Down stops it (Up needs a new press)");
    printf("navigation: repeats and fast scroll\n");
}

static void together(void) {
    scenario = "together";
    struct rn_input in = fresh_input(0);
    double now = 1;
    uint16_t both = PHONE_PAD_LEFT | PHONE_PAD_DOWN | PHONE_PAD_CROSS;
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, both), "left"), "first: Left");
    now += .3;   // a slow render
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, 0), "cross"), "then Cross, not dropped");
    now += .3;
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, 0), "down"), "then Down, not dropped");
    now += .2;
    CHECK(!poll(&in, now, PHONE_PAD_DOWN, 0), "Down's repeat waits from its delivery");
    now += .15;
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, 0), "down"), "then repeats");
    // a press and release within one slow render still counts once
    in = fresh_input(0);
    CHECK(same(poll(&in, now, 0, PHONE_PAD_SQUARE), "square"), "tap during a render");
    CHECK(!poll(&in, now + .1, 0, 0), "once");
    printf("together: queued in order\n");
}

static void gaps(void) {
    scenario = "gap";
    struct rn_input in = fresh_input(0);
    double now = 1;
    CHECK(same(poll(&in, now, PHONE_PAD_CROSS, PHONE_PAD_CROSS), "cross"), "Cross");
    now += .1;
    CHECK(!rn_input_key(&in, now, 0, 0, 0), "no sample");
    now += .3;
    // pad_input.h latches a held button as pressed again after a gap: not a new press
    CHECK(!poll(&in, now, PHONE_PAD_CROSS, PHONE_PAD_CROSS), "Cross held through the gap isn't pressed again");
    now += .1;
    CHECK(same(poll(&in, now, PHONE_PAD_CROSS | PHONE_PAD_SQUARE, PHONE_PAD_SQUARE), "square"), "a new button counts");
    now += .02;
    CHECK(!poll(&in, now, 0, 0) && same(poll(&in, now + .02, PHONE_PAD_CROSS, PHONE_PAD_CROSS), "cross"),
          "Cross again after a release");

    in = fresh_input(0);
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, PHONE_PAD_DOWN), "down"), "Down");
    now += .2;
    CHECK(!rn_input_key(&in, now, 0, 0, 0), "no sample: no repeat");
    now += .2;
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, PHONE_PAD_DOWN), "down"), "the repeat goes on after the gap");
    now += .05;
    CHECK(!poll(&in, now, PHONE_PAD_DOWN, 0), "at the repeat pace, not a new press");

    scenario = "queued through a gap";
    in = fresh_input(0);
    CHECK(same(poll(&in, now, 0, PHONE_PAD_LEFT | PHONE_PAD_RIGHT), "left"), "Left");
    CHECK(same(rn_input_key(&in, now + .1, 0, 0, 0), "right"), "Right still arrives without a sample");
    printf("gaps: no extra presses\n");
}

static void keyboard(void) {
    scenario = "after the keyboard";
    struct rn_input in = fresh_input(0);
    double now = 1;
    rn_input_reset(&in, 1);
    CHECK(!poll(&in, now, PHONE_PAD_CROSS | PHONE_PAD_DOWN, PHONE_PAD_CROSS | PHONE_PAD_DOWN),
          "presses from the keyboard are dropped");
    for (int i = 0; i < 60; i++) {
        now += .02;
        CHECK(!poll(&in, now, PHONE_PAD_CROSS | PHONE_PAD_DOWN, 0), "still held: no key, no repeat");
    }
    now += .02;
    CHECK(same(poll(&in, now, PHONE_PAD_CROSS | PHONE_PAD_DOWN | PHONE_PAD_LEFT, PHONE_PAD_LEFT), "left"),
          "a button that wasn't down counts");
    now += .02;
    CHECK(!poll(&in, now, PHONE_PAD_DOWN, 0), "letting go of Cross");
    now += .02;
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN | PHONE_PAD_CROSS, PHONE_PAD_CROSS), "cross"), "Cross pressed again");
    now += .02;
    CHECK(!poll(&in, now, 0, 0), "letting go of Down");
    now += .02;
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, PHONE_PAD_DOWN), "down"), "Down pressed again");

    scenario = "opening";
    rn_input_reset(&in, 0);   // phoned holds input back until neutral when a page opens
    CHECK(same(poll(&in, now, PHONE_PAD_DOWN, PHONE_PAD_DOWN), "down"), "a press right after opening counts");
    printf("keyboard and opening\n");
}

// phoned's samples (every 4 ms) through pad_input.h, the app polling every `tick` and only when it's free.
struct feed { struct fb_pad_input pad; struct rn_input in; double now, tick, busy_until; int keys[16]; char log[512]; };
static void feed_run(struct feed *f, double seconds, uint16_t held, double silent_from, double silent_to) {
    for (double end = f->now + seconds; f->now < end;) {
        double next = f->now + f->tick;
        for (double t = f->now; t < next; t += .004)
            if (t < silent_from || t >= silent_to) {
                static uint32_t seq;
                fb_pad_receive(&f->pad, ++seq, 1, held, t);
            }
        f->now = next;
        if (f->now < f->busy_until) continue;
        uint16_t h, p;
        int fresh = fb_pad_take(&f->pad, f->now, &h, &p);
        const char *k = rn_input_key(&f->in, f->now, fresh, h, p);
        if (!k) continue;
        if (strlen(f->log) + strlen(k) + 2 < sizeof f->log) { strcat(f->log, k); strcat(f->log, " "); }
        f->busy_until = f->now + .05;   // a render
    }
}
static void feed(void) {
    scenario = "feed";
    struct feed f = {.tick = .016, .now = 1};
    f.in = fresh_input(1);
    feed_run(&f, .2, 0, 0, 0);
    feed_run(&f, 1.5, PHONE_PAD_CROSS, 0, 0);
    feed_run(&f, .1, 0, 0, 0);
    CHECK(!strcmp(f.log, "cross "), "Cross held 1.5 s: %s", f.log);

    *f.log = 0;
    double t = f.now;
    feed_run(&f, 1, PHONE_PAD_CROSS, t + .3, t + .6);   // phoned stalls 300 ms while Cross is held
    feed_run(&f, .1, 0, 0, 0);
    CHECK(!strcmp(f.log, "cross "), "Cross held through a 300 ms stall: %s", f.log);

    *f.log = 0;
    feed_run(&f, .01, PHONE_PAD_SQUARE, 0, 0);   // a 10 ms tap
    feed_run(&f, .2, 0, 0, 0);
    CHECK(!strcmp(f.log, "square "), "a quick tap: %s", f.log);

    *f.log = 0;
    f.busy_until = f.now + .5;   // a long render: two taps on different buttons while it runs
    feed_run(&f, .03, PHONE_PAD_LEFT, 0, 0);
    feed_run(&f, .03, 0, 0, 0);
    feed_run(&f, .03, PHONE_PAD_TRIANGLE, 0, 0);
    feed_run(&f, .6, 0, 0, 0);
    CHECK(!strcmp(f.log, "left triangle "), "taps during a long render: %s", f.log);

    *f.log = 0;
    feed_run(&f, .5, PHONE_PAD_R1, 0, 0);
    feed_run(&f, .1, 0, 0, 0);
    feed_run(&f, 1.2, PHONE_PAD_DOWN, 0, 0);
    feed_run(&f, .1, 0, 0, 0);
    CHECK(!strncmp(f.log, "pageDown down down ", 19) && strstr(f.log, "fastDown") && !strstr(f.log, "up"),
          "R1 once, then Down repeating into fast: %s", f.log);
    printf("feed: %s\n", f.log);
}

int main(void) {
    mapping();
    actions_held();
    navigation();
    together();
    gaps();
    keyboard();
    feed();
    printf("failures %d\n", fails);
    return fails != 0;
}
