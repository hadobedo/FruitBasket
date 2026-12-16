// Owned portrait presenter (experimental, app side only). Pairs with phonekit.portrait.screen(app, owned=True):
// eight late-bound 256 x 256 squares (TXT_FRUITBASKET_S0..7, INT_OWNED_READY) over the 384 x 640 fallback.
//
// Nothing on the console fills the fruitbasket_s0..7 dictionaries yet. owned_provider is that missing piece: with
// no provider (or one whose put never succeeds) INT_OWNED_READY stays 0 and only the fallback shows. Tested on the
// desktop SDK only (tests/owned_present_test.py).
//
// The order this keeps, one owned_tick per app_tick:
// - a square's name goes out in an earlier tick than its ready bit (client.c sends a tick's ints before its texts)
// - the mask is all eight only while every dictionary holds the same frame's square under its own name
// - a lost or closing square has its bit cleared first; its name is cleared and the provider told to drop it in a
//   later tick, so the host never sees a ready bit on a binding that's going away
// - the fallback is drawn whenever the mask is (or was) short of all eight, and redrawn with the latest frame when
//   the owned squares stop showing
// - closing forgets the frame; frames rendered before a close (owned_session) are refused after it
// - every square put was asked for (even one that answered 0 and may still be queued in the provider) is dropped
//   exactly once when it's lost or the phone closes, and not put again until a later tick; a square that was never
//   asked for isn't dropped
#pragma once
#include "app_gen.h"
#include "phone.h"
#include <stdint.h>
#include <string.h>

#define OWNED_N 8
#define OWNED_ALL 0xFFu
#define OWNED_SQUARE 65536u                       // one 256 x 256 BC7 square
#define OWNED_FRAME (OWNED_N * OWNED_SQUARE)      // encodeNative's 512 x 1024 output, squares rows from the top
#define OWNED_HD_FRAME (384u * 640u)              // encodeHD's output

static const int owned_text[OWNED_N] = {TXT_FRUITBASKET_S0, TXT_FRUITBASKET_S1, TXT_FRUITBASKET_S2,
                                        TXT_FRUITBASKET_S3, TXT_FRUITBASKET_S4, TXT_FRUITBASKET_S5,
                                        TXT_FRUITBASKET_S6, TXT_FRUITBASKET_S7};
static const char *const owned_name[OWNED_N] = {"fruitbasket_s0", "fruitbasket_s1", "fruitbasket_s2",
                                               "fruitbasket_s3", "fruitbasket_s4", "fruitbasket_s5",
                                               "fruitbasket_s6", "fruitbasket_s7"};

struct owned_provider {
    // Put square i (OWNED_SQUARE bytes) into the dictionary named owned_name[i]. 1: it holds exactly these bytes
    // now. 0: not yet (tried again next tick). Negative: that dictionary is gone (handled as a loss).
    int (*put)(void *ctx, int i, const unsigned char *square);
    // 1 while square i's dictionary still exists and holds the last bytes put there.
    int (*alive)(void *ctx, int i);
    // The app no longer binds square i (its bit was cleared in an earlier tick): the provider may free or reuse it.
    // Also called for a square whose put answered 0 and was never confirmed: anything still queued or in flight for
    // it must be cancelled, or retired once it's in. Until the next put for i, nothing for i may come back.
    void (*drop)(void *ctx, int i);
    void *ctx;
};

struct owned {
    const struct owned_provider *provider;   // NULL: fallback only
    void (*hd)(const unsigned char *frame);  // draws the fallback pictures (NULL clears them)
    unsigned session;                        // bumped on every close
    int open, fresh;                         // fresh: a frame arrived since the last tick
    uint8_t put;      // squares whose dictionary holds frame's square
    uint8_t held;     // squares put was asked for since their last drop (confirmed or not): each needs one drop
    uint8_t changed;  // squares that differ from the last frame
    uint8_t named;    // squares whose name was written in an earlier tick
    uint8_t naming;   // names written this tick (count as named from the next one)
    uint8_t mask;     // what INT_OWNED_READY says
    uint8_t unbind;   // bits already cleared: clear the name and drop next tick
    uint8_t have;     // 1 once this session has a frame
    uint8_t hd_stale; // a frame came while the owned squares showed: the fallback is behind
    // Optional (owned_on_frame): owned_frame took a new whole frame (OWNED_FRAME bytes at native, this struct's own
    // copy: unchanged until the next owned_frame). Called before any put of its squares. A provider that moves whole
    // snapshots (owned_link.h) sends it from here, and put only confirms squares of the frame it was last given.
    void (*on_frame)(void *ctx, const unsigned char *native);
    void *on_frame_ctx;
    unsigned char frame[OWNED_FRAME], hdframe[OWNED_HD_FRAME];
};

static inline void owned_init(struct owned *o, const struct owned_provider *provider,
                              void (*hd)(const unsigned char *)) {
    memset(o, 0, sizeof *o);
    o->provider = provider;
    o->hd = hd;
}

static inline void owned_on_frame(struct owned *o, void (*fn)(void *, const unsigned char *), void *ctx) {
    o->on_frame = fn;
    o->on_frame_ctx = ctx;
}

// The session a render belongs to: pass it back to owned_frame.
static inline unsigned owned_session(const struct owned *o) { return o->session; }

// A finished render: the same paint as encodeNative (OWNED_FRAME bytes) and encodeHD (OWNED_HD_FRAME bytes).
// -1 (and nothing kept) when the phone closed since that render started, or isn't open. hd may be NULL only when
// there's no hd callback (the app draws the fallback itself, as settle.h's client does).
static inline int owned_frame(struct owned *o, unsigned session, const unsigned char *native,
                              const unsigned char *hd) {
    if (!o->open || session != o->session || (!hd && o->hd)) return -1;
    for (int i = 0; i < OWNED_N; i++)
        if (!o->have || memcmp(o->frame + (size_t)i * OWNED_SQUARE, native + (size_t)i * OWNED_SQUARE, OWNED_SQUARE))
            o->changed |= (uint8_t)(1u << i);
    memcpy(o->frame, native, OWNED_FRAME);
    if (hd) memcpy(o->hdframe, hd, OWNED_HD_FRAME);
    o->have = 1;
    o->fresh = 1;
    if (o->on_frame) o->on_frame(o->on_frame_ctx, o->frame);
    return 0;
}

static inline void owned_set_mask(struct owned *o, uint8_t mask) {
    if (mask == o->mask) return;
    o->mask = mask;
    phone_int(INT_OWNED_READY, mask);
}

static inline void owned_drop(struct owned *o, int i) {
    o->held &= (uint8_t)~(1u << i);
    if (o->provider && o->provider->drop) o->provider->drop(o->provider->ctx, i);
}

// Once per app_tick. visible: phone_live_picture_visible() (and the app's own open state).
static inline void owned_tick(struct owned *o, int visible) {
    const struct owned_provider *p = o->provider;
    o->named |= o->naming;
    o->naming = 0;
    // bits cleared in an earlier tick: now the names and the dictionaries
    uint8_t released = o->unbind;
    for (int i = 0; i < OWNED_N; i++) {
        uint8_t bit = (uint8_t)(1u << i);
        if (!(released & bit)) continue;
        if (o->named & bit) phone_text(owned_text[i], "");
        if (o->held & bit) owned_drop(o, i);
        o->named &= (uint8_t)~bit;
        o->put &= (uint8_t)~bit;
    }
    o->unbind = 0;
    if (!visible) {
        if (o->open) {
            o->open = 0;
            o->session++;
            o->have = o->fresh = o->hd_stale = 0;
            o->changed = 0;
            if (o->hd) o->hd(NULL);
        }
        // every square goes: the bits now, the names and dictionaries (queued ones too) next tick
        o->unbind = o->named | o->put | o->held;
        owned_set_mask(o, 0);
        return;
    }
    o->open = 1;
    int fresh = o->fresh;
    uint8_t was = o->mask, lost = 0;
    if (p && p->alive)
        for (int i = 0; i < OWNED_N; i++)
            if (o->put & (1u << i) && p->alive(p->ctx, i) != 1) lost |= (uint8_t)(1u << i);
    o->put &= (uint8_t)~lost;
    if (o->have && p && p->put)
        for (int i = 0; i < OWNED_N; i++) {
            uint8_t bit = (uint8_t)(1u << i);
            // (a name cleared this tick is written again in a later one, so the host sees it change)
            if ((lost | released) & bit || (o->put & bit && !(o->changed & bit))) continue;
            o->held |= bit;
            int r = p->put(p->ctx, i, o->frame + (size_t)i * OWNED_SQUARE);
            if (r == 1) {
                o->put |= bit;
                o->changed &= (uint8_t)~bit;
                if (!(o->named & bit)) {
                    phone_text(owned_text[i], owned_name[i]);
                    o->naming |= bit;
                }
            } else {
                o->put &= (uint8_t)~bit;
                if (r < 0) lost |= bit;
            }
        }
    o->fresh = 0;
    uint8_t bound = o->named | o->naming;
    o->unbind = lost & bound;   // (their names go next tick, after the cleared bit)
    for (int i = 0; i < OWNED_N; i++)
        if (lost & ~bound & o->held & (1u << i)) owned_drop(o, i);   // (never named: nothing binds it)
    uint8_t mask = o->put & o->named & (uint8_t)~lost;
    // The fallback stays current while it might show. While the owned squares show it waits, and catches up as
    // soon as they stop.
    if (o->have && o->hd) {
        if (fresh && was == OWNED_ALL && mask == OWNED_ALL) o->hd_stale = 1;
        else if (fresh || (o->hd_stale && mask != OWNED_ALL)) {
            o->hd(o->hdframe);
            o->hd_stale = 0;
        }
    }
    owned_set_mask(o, mask);
}
