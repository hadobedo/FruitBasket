// phoned's side of the audio state version: which one audiod reads, and the datagram for it. Included once (host.c).
// A mixer before v5 only reads v4 (eight slots): with it the host keeps app audio to slots 0..7.
#pragma once
#include "audio_proto.h"

#define AUDIO_HOST_HEARD 0.75   // seconds a READY counts for (audiod sends one every 250 ms)

static double audio_host_any_until, audio_host_v5_until;

// A READY offering `version` (audio_ready_version of the datagram) arrived at `now`. v5 stays chosen while the mixer
// keeps offering it: a late or stray plain READY doesn't move the host back to v4 until v5 has gone quiet.
static inline void audio_host_ready(unsigned version, double now) {
    if (version != AUDIO_VERSION && version != AUDIO_VERSION_V5) return;
    audio_host_any_until = now + AUDIO_HOST_HEARD;
    if (version == AUDIO_VERSION_V5) audio_host_v5_until = now + AUDIO_HOST_HEARD;
}
// The state version to send now: 5, 4, or 0 (no mixer heard: send nothing, no PH_CAP_AUDIO).
static inline unsigned audio_host_version(double now) {
    if (now < audio_host_v5_until) return AUDIO_VERSION_V5;
    if (now < audio_host_any_until) return AUDIO_VERSION;
    return 0;
}
// The datagram for `state` in `version` into dst (AUDIO_STATE_MAX bytes); its size, or 0 for another version.
// h.ms comes from state; version, type and count are filled in. v5 carries slots up to the last one in use.
// v4 carries slots 0..7 only: anything in 8..15 is left out, so the host must not give those slots audio then.
static inline size_t audio_host_encode(void *dst, const struct audio_state *state, unsigned version) {
    struct audio_state s = *state;
    s.h.version = (uint8_t)version; s.h.type = AUDIO_STATE; s.h.frames = 0;
    if (version == AUDIO_VERSION) {
        struct audio_state_v4 v;
        memset(&v, 0, sizeof v);   // (no stray padding on the wire)
        memcpy(&v, &s, offsetof(struct audio_state_v4, apps));
        ((uint8_t *)&v)[offsetof(struct audio_state, count)] = 0;
        memcpy(v.apps, s.apps, sizeof v.apps);
        memcpy(dst, &v, sizeof v);
        return sizeof v;
    }
    if (version != AUDIO_VERSION_V5) return 0;
    unsigned count = AUDIO_MAXAPPS;
    while (count && !s.apps[count - 1].id && !s.apps[count - 1].token && !s.apps[count - 1].port) count--;
    s.count = (uint8_t)count;
    size_t n = audio_state_size(count);
    memcpy(dst, &s, n);
    return n;
}
