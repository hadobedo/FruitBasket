// DualSense samples (phone_pad_state) to the key names in keys.h, one key per call. client.c calls rn_input_key()
// whenever it can start a render, and only then, so a key is never delivered twice and a slow render slows repeats
// down instead of piling them up.
//
// - Up / Down: one key on the press, then repeats while held (RN_REPEAT_DELAY, then every RN_REPEAT_EVERY). Only the
//   arrow pressed last repeats. With paging (RN_PAGING), a hold past RN_FAST_AFTER gives fastUp / fastDown.
// - Every other mapped button: one key per press, never on a hold. Presses that arrive together wait their turn in
//   rn_pad_keys order instead of being dropped.
// - Not mapped: Circle (the game's back: it leaves the page) and Options (the game's pause; the RN client doesn't
//   capture it). Opt-in: while in->circle is set (circle.h: the app has taken Circle from the game), Circle gives
//   "circle", one per press, after the buttons above. Presses while it's clear are dropped, never kept for later.
// - After a gap in the samples, a button held since before the gap isn't a new press (pad_input.h latches one).
// - rn_input_reset(in, 1) after the keyboard: presses latched while it was up are dropped, and buttons still down
//   stay ignored until they're released.
#pragma once
#include <stdint.h>
#include "phone.h"

#define RN_REPEAT_DELAY .34
#define RN_REPEAT_EVERY .115
#define RN_FAST_AFTER .8
#define RN_FAST_EVERY .075
#define RN_PAD_ARROWS (PHONE_PAD_UP | PHONE_PAD_DOWN)

// Delivery order for presses that arrive together. L1 / R1: pageUp / pageDown with paging.
static const struct rn_pad_key { uint16_t bit; const char *key; } rn_pad_keys[] = {
    {PHONE_PAD_LEFT, "left"},   {PHONE_PAD_RIGHT, "right"},       {PHONE_PAD_CROSS, "cross"},
    {PHONE_PAD_L1, "l1"},       {PHONE_PAD_R1, "r1"},             {PHONE_PAD_UP, "up"},
    {PHONE_PAD_DOWN, "down"},   {PHONE_PAD_SQUARE, "square"},     {PHONE_PAD_TRIANGLE, "triangle"},
    {PHONE_PAD_L2, "l2"},       {PHONE_PAD_R2, "r2"},             {PHONE_PAD_L3, "l3"},
    {PHONE_PAD_R3, "r3"},
};
#define RN_PAD_KEYS ((int)(sizeof rn_pad_keys / sizeof *rn_pad_keys))

struct rn_input {
    int paging;                 // L1 / R1 page, long Up / Down holds go fast
    uint16_t queued;            // presses not delivered yet
    uint16_t down;              // held at the last fresh sample
    uint16_t blocked;           // ignored until released (rn_input_reset(in, 1))
    uint16_t nav;               // the arrow that repeats
    uint8_t gap, drop;
    uint8_t circle;             // 1: Circle is the app's (circle.h sets it), 0: the game's
    double repeat, hold_start;
};

static inline uint16_t rn_pad_mapped(void) {
    uint16_t m = 0;
    for (int i = 0; i < RN_PAD_KEYS; i++) m |= rn_pad_keys[i].bit;
    return m;
}

// Opening the page (the host already holds input back until the controller is neutral) or coming back from the
// keyboard (wait_release).
static inline void rn_input_reset(struct rn_input *in, int wait_release) {
    in->queued = in->down = in->blocked = in->nav = 0;
    in->gap = 0;
    in->drop = !!wait_release;
}

static inline const char *rn_input_key(struct rn_input *in, double now, int fresh, uint16_t held, uint16_t pressed) {
    if (!fresh) {
        in->gap = 1;   // no sample: keep what's queued and the repeat, but don't judge holds
    } else {
        if (in->drop) {
            in->drop = 0;
            in->blocked = held;
            pressed = 0;
        }
        in->blocked &= held;
        if (in->gap) pressed &= ~(in->down & held);
        in->gap = 0;
        in->down = held;
        held &= ~in->blocked;
        in->queued |= pressed & ~in->blocked & (rn_pad_mapped() | (in->circle ? PHONE_PAD_CIRCLE : 0));
    }
    if (!in->circle) in->queued &= (uint16_t)~PHONE_PAD_CIRCLE;
    for (int i = 0; i < RN_PAD_KEYS; i++) {
        const struct rn_pad_key *k = &rn_pad_keys[i];
        if (!(in->queued & k->bit)) continue;
        in->queued &= ~k->bit;
        if (k->bit & RN_PAD_ARROWS) {
            in->nav = k->bit;
            in->repeat = now + RN_REPEAT_DELAY;
            in->hold_start = now;
        }
        if (in->paging && (k->bit & (PHONE_PAD_L1 | PHONE_PAD_R1)))
            return k->bit == PHONE_PAD_L1 ? "pageUp" : "pageDown";
        return k->key;
    }
    if (in->queued & PHONE_PAD_CIRCLE) {
        in->queued &= (uint16_t)~PHONE_PAD_CIRCLE;
        return "circle";
    }
    if (!fresh || !in->nav) return 0;
    if (!(held & in->nav)) {
        in->nav = 0;
        return 0;
    }
    if (now < in->repeat) return 0;
    int up = in->nav == PHONE_PAD_UP;
    if (in->paging && now - in->hold_start >= RN_FAST_AFTER) {
        in->repeat = now + RN_FAST_EVERY;
        return up ? "fastUp" : "fastDown";
    }
    in->repeat = now + RN_REPEAT_EVERY;
    return up ? "up" : "down";
}

// Circle down at the last fresh sample (circle.h waits for its release before giving Circle back to the game).
static inline int rn_input_circle_held(const struct rn_input *in) { return !!(in->down & PHONE_PAD_CIRCLE); }
