// App audio (PCM v1, state v4 or v5). Loopback UDP, little endian. Source port ties PCM to the app's phoned registration.
#pragma once
#include "proto.h"
#include <string.h>
#include <time.h>

#define AUDIO_PORT 9121
// READY: a ph_hdr from AUDIO_PORT to PH_PORT every 250 ms, token = AUDIO_VERSION (4) so every host takes it. A mixer
// that also reads state v5 says so in the slug (AUDIO_READY_V5), which hosts before v5 never look at. One datagram:
// an old host answers any other type-32 message (PH_ROW's number too) with a RESET.
#define AUDIO_READY 32
#define AUDIO_READY_V5 "audiod v5"
#define AUDIO_VERSION 4     // state v4: fixed eight slots (PH_MAXAPPS), what every mixer reads
#define AUDIO_VERSION_V5 5  // state v5: a count, then that many slots, up to AUDIO_MAXAPPS
#define AUDIO_MAXAPPS 18
#define AUDIO_V5_APPS 16    // what a v5 mixer reads unless its READY says it carries 18 (AUDIO_READY_18): 0.3.3 and older
// The READY slug of a mixer that carries 18: "audiod v5", a NUL, then "18". Hosts read the slug up to its NUL, so every
// host still sees AUDIO_READY_V5; this host also looks past it.
#define AUDIO_READY_18 "audiod v5\0" "18"
#define AUDIO_READY_18_AT (sizeof AUDIO_READY_V5)
#define AUDIO_V4_APPS 8
#define AUDIO_PCM_VERSION 1
#define AUDIO_MAX 512
#define AUDIO_PCM 1
#define AUDIO_STATE 2
struct audio_header { uint8_t version, type; uint16_t frames; uint32_t ms; };
struct audio_packet {
    struct audio_header h;
    uint32_t app, token, stream, seq, flags;
    int16_t pcm[2 * AUDIO_MAX];  // zero frames flushes the stream
};
struct audio_app {
    uint32_t id, token;
    uint16_t port;              // network order
    uint8_t shown, volume;
};
// The host's and mixer's view, and state v5 on the wire: sent up to apps[count] (audio_state_size).
// apps[i] is slot i: a slot's PCM stream is reset when its id, token or port changes.
struct audio_state {
    struct audio_header h;
    uint16_t tv_ms, pad_ms;
    uint8_t phone, tv_volume, pad_volume;
    uint8_t count;              // v5: slots that follow; v4: padding
    struct audio_app apps[AUDIO_MAXAPPS];
};
// State v4 on the wire, exactly as before v5 (112 bytes): a mixer before v5 drops any other size.
struct audio_state_v4 {
    struct audio_header h;
    uint16_t tv_ms, pad_ms;
    uint8_t phone, tv_volume, pad_volume;
    struct audio_app apps[AUDIO_V4_APPS];
};
#define AUDIO_STATE_MAX sizeof(struct audio_state)
_Static_assert(sizeof(struct audio_app) == 12, "audio_app wire size");
_Static_assert(sizeof(struct audio_state_v4) == 112, "state v4 wire size");
_Static_assert(offsetof(struct audio_state, apps) == offsetof(struct audio_state_v4, apps), "shared state prefix");
_Static_assert(PH_MAXAPPS <= AUDIO_MAXAPPS, "slots");

static inline size_t audio_state_size(unsigned count) {
    return offsetof(struct audio_state, apps) + (size_t)count * sizeof(struct audio_app);
}
// A state datagram of n bytes as the mixer's view: its version (4 or 5), or 0 if it's not a whole, valid state.
// Slots it doesn't carry are empty.
static inline unsigned audio_state_decode(struct audio_state *out, const void *src, size_t n) {
    struct audio_header h;
    if (n < sizeof h) return 0;
    memcpy(&h, src, sizeof h);
    if (h.type != AUDIO_STATE) return 0;
    memset(out, 0, sizeof *out);
    if (h.version == AUDIO_VERSION) {
        if (n != sizeof(struct audio_state_v4)) return 0;
        memcpy(out, src, offsetof(struct audio_state, count));
        memcpy(out->apps, (const uint8_t *)src + offsetof(struct audio_state_v4, apps), sizeof(struct audio_state_v4) - offsetof(struct audio_state_v4, apps));
        out->count = AUDIO_V4_APPS;
        return AUDIO_VERSION;
    }
    if (h.version == AUDIO_VERSION_V5) {
        if (n < offsetof(struct audio_state, apps)) return 0;
        memcpy(out, src, offsetof(struct audio_state, apps));
        if (out->count > AUDIO_MAXAPPS || n != audio_state_size(out->count)) { memset(out, 0, sizeof *out); return 0; }
        memcpy(out->apps, (const uint8_t *)src + offsetof(struct audio_state, apps), out->count * sizeof(struct audio_app));
        return AUDIO_VERSION_V5;
    }
    return 0;
}
// The slots a v5 READY's mixer carries: 18 with AUDIO_READY_18's mark after the NUL, else 16.
static inline unsigned audio_ready_slots(const struct ph_hdr *h) {
    return !memcmp(h->slug + AUDIO_READY_18_AT, "18", 3) ? AUDIO_MAXAPPS : AUDIO_V5_APPS;
}
// The newest state version a READY of n bytes offers (4 or 5), 0 if it isn't one. A token-5 READY is taken as v5 too.
static inline unsigned audio_ready_version(const struct ph_hdr *h, size_t n) {
    if (n != sizeof *h || h->type != AUDIO_READY || h->ver != PH_VER) return 0;
    if (h->token == AUDIO_VERSION_V5) return AUDIO_VERSION_V5;
    if (h->token != AUDIO_VERSION) return 0;
    return !strncmp(h->slug, AUDIO_READY_V5, sizeof h->slug) ? AUDIO_VERSION_V5 : AUDIO_VERSION;
}

static inline int audio_flags_valid(unsigned flags) {
    // phone.h: low two bits select outputs, next two encode visibility (0, 1 or 2).
    return (flags & 3) && (flags >> 2) <= 2;
}

static inline uint32_t audio_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
