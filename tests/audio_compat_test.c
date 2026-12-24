// Audio state v4 / v5: READY negotiation, encoding, and old/new host and mixer pairs.
#include <assert.h>
#include <stdio.h>
#include <netinet/in.h>
#include "audio_proto.h"

static unsigned host_port, audio_port;
#undef PH_PORT
#undef AUDIO_PORT
#define PH_PORT host_port
#define AUDIO_PORT audio_port
#define main audiod_main
#include "../sdk/audiod/audiod.c"
#undef main
#include "audio_host.h"

static int16_t tv[2 * AUDIO_BLOCK], pad[AUDIO_BLOCK];
uint32_t audio_out_inject_after;
int audio_out_midgame;
int audio_out_open(void) { assert(0 && "no speaker in this test"); return -1; }
void audio_out_close(void) {}
int audio_out_write(const int16_t stereo[2 * AUDIO_BLOCK], const int16_t mono[AUDIO_BLOCK]) {
    memcpy(tv, stereo, sizeof tv); memcpy(pad, mono, sizeof pad);
    return 0;
}

// The 0.2.9 host and mixer, as they check each other's messages.
static int old_host_takes_ready(const void *m, size_t n) {
    const struct ph_hdr *h = m;
    return n >= sizeof *h && h->ver == PH_VER && h->type == AUDIO_READY && n == sizeof *h && h->token == 4;
}
static int old_mixer_takes_state(const void *m, size_t n) {
    const struct audio_header *h = m;
    return n >= sizeof *h && h->version == 4 && h->type == AUDIO_STATE && n == 112;
}

static struct audio_app slot(unsigned k) { return (struct audio_app){ 0x1000 + k, 100 + k, (uint16_t)htons(20000 + k), 1, 100 }; }
static struct audio_state with_apps(unsigned apps, uint32_t ms) {
    struct audio_state s = { .h = { 0, 0, 0, ms }, .tv_volume = 100, .pad_volume = 30, .phone = 1, .pad_ms = 220 };
    for (unsigned k = 0; k < apps; k++) s.apps[k] = slot(k);
    return s;
}

static void check_ready(void) {
    // A new mixer's READY is the old one's to an old host: same size, token 4.
    assert(old_host_takes_ready(&ready, sizeof ready));
    assert(audio_ready_version(&ready, sizeof ready) == AUDIO_VERSION_V5);
    struct ph_hdr old = { .type = AUDIO_READY, .ver = PH_VER, .len = sizeof old, .token = AUDIO_VERSION };
    assert(audio_ready_version(&old, sizeof old) == AUDIO_VERSION);
    struct ph_hdr h = old;
    h.token = 5; assert(audio_ready_version(&h, sizeof h) == AUDIO_VERSION_V5);
    h.token = 6; assert(!audio_ready_version(&h, sizeof h));
    h = ready; h.ver = PH_VER + 1; assert(!audio_ready_version(&h, sizeof h));
    h = ready; h.type = AUDIO_READY + 1; assert(!audio_ready_version(&h, sizeof h));
    assert(!audio_ready_version(&ready, sizeof ready - 1));
    h = old; strcpy(h.slug, "audiod v5x"); assert(audio_ready_version(&h, sizeof h) == AUDIO_VERSION);
    h = old; strcpy(h.slug, "audiod v6"); assert(audio_ready_version(&h, sizeof h) == AUDIO_VERSION);

    // Host: nothing heard, v4 only (old mixer), v5 offered, a late plain READY, v5 gone quiet, everything gone.
    assert(!audio_host_version(0));
    audio_host_ready(AUDIO_VERSION, 0);
    assert(audio_host_version(0) == AUDIO_VERSION && audio_host_version(0.74) == AUDIO_VERSION);
    audio_host_ready(AUDIO_VERSION_V5, 0.1);
    assert(audio_host_version(0.1) == AUDIO_VERSION_V5);
    audio_host_ready(AUDIO_VERSION, 0.5);   // (in flight from before, or a stray old mixer)
    assert(audio_host_version(0.5) == AUDIO_VERSION_V5 && audio_host_version(0.84) == AUDIO_VERSION_V5);
    assert(audio_host_version(0.86) == AUDIO_VERSION && audio_host_version(1.24) == AUDIO_VERSION);
    assert(!audio_host_version(1.26));
    audio_host_ready(7, 2); audio_host_ready(0, 2); assert(!audio_host_version(2));
    audio_host_ready(AUDIO_VERSION_V5, 3); assert(audio_host_version(3.5) == AUDIO_VERSION_V5);
    // A new mixer replaced by an old one: v4 once v5 goes quiet.
    audio_host_ready(AUDIO_VERSION, 3.6); assert(audio_host_version(3.76) == AUDIO_VERSION);
    audio_host_ready(AUDIO_VERSION_V5, 10);   // (leave it on v5 for the pairs below)
}

static void check_encoding(void) {
    uint8_t wire[AUDIO_STATE_MAX];
    struct audio_state got;
    assert(sizeof(struct audio_state) == 232 && AUDIO_STATE_MAX == 232);   // (18 slots)
    static const unsigned counts[] = { 0, 1, 8, 9, 16, 17, 18 };
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; i++) {
        unsigned c = counts[i];
        struct audio_state s = with_apps(c, 1234);
        size_t n = audio_host_encode(wire, &s, AUDIO_VERSION_V5);
        assert(n == 16 + 12 * c && wire[0] == 5 && wire[1] == AUDIO_STATE && wire[15] == c);
        assert(!old_mixer_takes_state(wire, n));   // (eight slots are 112 bytes too, but version 5)
        assert(audio_state_decode(&got, wire, n) == AUDIO_VERSION_V5 && got.count == c && got.h.ms == 1234);
        assert(got.tv_volume == 100 && got.pad_volume == 30 && got.pad_ms == 220 && got.phone);
        for (unsigned k = 0; k < AUDIO_MAXAPPS; k++)
            assert(!memcmp(&got.apps[k], k < c ? &s.apps[k] : &(struct audio_app){0}, sizeof got.apps[k]));
        assert(!audio_state_decode(&got, wire, n - 1) && !audio_state_decode(&got, wire, n + 1));

        // v4: always 112 bytes, slots 0..7; a ninth app is left out (the host keeps audio to eight then).
        n = audio_host_encode(wire, &s, AUDIO_VERSION);
        assert(n == 112 && old_mixer_takes_state(wire, n) && !wire[15]);
        assert(audio_state_decode(&got, wire, n) == AUDIO_VERSION && got.count == AUDIO_V4_APPS);
        for (unsigned k = 0; k < AUDIO_MAXAPPS; k++)
            assert(!memcmp(&got.apps[k], k < c && k < 8 ? &s.apps[k] : &(struct audio_app){0}, sizeof got.apps[k]));
    }
    // A gap: v5 carries up to the last slot in use.
    struct audio_state s = with_apps(0, 1); s.apps[12] = slot(12);
    assert(audio_host_encode(wire, &s, AUDIO_VERSION_V5) == 16 + 12 * 13);
    assert(!audio_host_encode(wire, &s, 0) && !audio_host_encode(wire, &s, 6));
    // A 16-slot mixer (0.3.3 and older) drops a state of more: encoded for it, slots 16.. are left out.
    s = with_apps(18, 1);
    assert(audio_host_encode_slots(wire, &s, AUDIO_VERSION_V5, AUDIO_V5_APPS) == 16 + 12 * 16 && wire[15] == 16);
    assert(audio_state_decode(&got, wire, 16 + 12 * 16) == AUDIO_VERSION_V5 && !got.apps[16].id && !got.apps[17].id);
    // READY: "audiod v5" for every host, its 18 after the NUL for this one
    { struct ph_hdr r = { .type = AUDIO_READY, .ver = PH_VER, .len = sizeof r, .token = AUDIO_VERSION, .slug = AUDIO_READY_18 };
      assert(!strcmp(r.slug, AUDIO_READY_V5) && audio_ready_version(&r, sizeof r) == AUDIO_VERSION_V5 && audio_ready_slots(&r) == 18);
      struct ph_hdr o = { .type = AUDIO_READY, .ver = PH_VER, .len = sizeof o, .token = AUDIO_VERSION, .slug = AUDIO_READY_V5 };
      assert(audio_ready_version(&o, sizeof o) == AUDIO_VERSION_V5 && audio_ready_slots(&o) == 16); }
    // Counts past 18 and lengths that don't match their count.
    s = with_apps(18, 1);
    size_t n = audio_host_encode(wire, &s, AUDIO_VERSION_V5);
    wire[15] = 19; assert(!audio_state_decode(&got, wire, n));
    uint8_t big[16 + 12 * 19] = {0}; memcpy(big, wire, n); assert(!audio_state_decode(&got, big, sizeof big));
    wire[15] = 2; assert(!audio_state_decode(&got, wire, 16 + 12 * 3));
    assert(audio_state_decode(&got, wire, 16 + 12 * 2) == AUDIO_VERSION_V5 && got.count == 2 && !got.apps[2].id);
    assert(!audio_state_decode(&got, wire, 15) && !audio_state_decode(&got, wire, 4));
    wire[1] = AUDIO_PCM; assert(!audio_state_decode(&got, wire, 16 + 12 * 2));
    n = audio_host_encode(wire, &s, AUDIO_VERSION);
    wire[0] = 3; assert(!audio_state_decode(&got, wire, n));
}

static int listener(struct sockaddr_in *addr) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    *addr = (struct sockaddr_in){ .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    assert(!bind(fd, (struct sockaddr *)addr, sizeof *addr));
    socklen_t len = sizeof *addr;
    assert(!getsockname(fd, (struct sockaddr *)addr, &len));
    return fd;
}
static void packet(int fd, struct sockaddr_in to, const void *data, size_t size) {
    assert(sendto(fd, data, size, 0, (struct sockaddr *)&to, sizeof to) == (ssize_t)size);
}
static int loud(void) { for (int i = 0; i < AUDIO_BLOCK; i++) if (tv[2*i] || tv[2*i+1]) return 1; return 0; }
// One block of sound from slot k's app, then mixed until it's heard (or not).
static int plays(unsigned k, uint32_t now) {
    static uint32_t seq;
    struct audio_packet p = { .h = { AUDIO_PCM_VERSION, AUDIO_PCM, 1, now }, .app = 0x1000 + k, .token = 100 + k,
        .stream = 9, .seq = ++seq, .flags = PHONE_AUDIO_TV | PHONE_AUDIO_BACKGROUND, .pcm = {8000, 8000} };
    enqueue(&p, htons(20000 + k), now);
    int heard = 0;
    for (int i = 0; i < 4; i++) { mix(now); heard |= loud(); }
    for (int i = 0; i < AUDIO_MAXAPPS; i++) if (streams[i].active) flush(&streams[i]);
    return heard;
}

static void check_pairs(void) {
    struct sockaddr_in hostaddr, mixaddr;
    int host = listener(&hostaddr), fd = listener(&mixaddr);
    host_port = ntohs(hostaddr.sin_port); audio_port = ntohs(mixaddr.sin_port);
    uint8_t wire[AUDIO_STATE_MAX];

    // new host / new mixer: v5, all sixteen slots play.
    uint32_t now = audio_ms();
    struct audio_state s = with_apps(16, now);
    unsigned v = audio_host_version(10);
    assert(v == AUDIO_VERSION_V5);
    packet(host, mixaddr, wire, audio_host_encode(wire, &s, v)); receive_audio(fd, now);
    assert(state.h.version == AUDIO_VERSION_V5 && state.count == 16);
    assert(plays(0, now) && plays(8, now) && plays(15, now));
    // A v4 state after it (a host taking over mid-game, or one still in flight) waits until v5 goes quiet.
    struct audio_state_v4 old = { .h = { 4, AUDIO_STATE, 0, now + 1 }, .tv_volume = 100, .pad_volume = 30, .phone = 1 };
    for (int k = 0; k < 8; k++) old.apps[k] = slot(k);
    old.apps[0].token = 999;
    packet(host, mixaddr, &old, sizeof old); receive_audio(fd, now + 1);
    assert(state.h.version == AUDIO_VERSION_V5 && state.apps[0].token == 100 && state.apps[15].id);
    mix(now + 351); assert(!state.h.version);   // (v5 quiet: audiod forgets it)
    // old host / new mixer: the 0.2.9 state as is.
    old.h.ms = now + 352;
    packet(host, mixaddr, &old, sizeof old); receive_audio(fd, now + 352);
    assert(state.h.version == AUDIO_VERSION && state.apps[0].token == 999 && !state.apps[8].id && !streams[8].id);
    old.apps[0].token = 100;
    old.h.ms = now + 353; packet(host, mixaddr, &old, sizeof old); receive_audio(fd, now + 353);
    assert(plays(0, now + 353) && plays(7, now + 353) && !plays(8, now + 353));
    // ... and a v5 host after it is taken at once.
    s.h.ms = now + 354; s.apps[3].volume = 50;
    packet(host, mixaddr, wire, audio_host_encode(wire, &s, AUDIO_VERSION_V5)); receive_audio(fd, now + 354);
    assert(state.h.version == AUDIO_VERSION_V5 && state.apps[3].volume == 50 && plays(12, now + 354));
    // Fewer slots: the ones left out are emptied and their streams reset.
    streams[12].id = 9; streams[12].seq = 5;
    s = with_apps(3, now + 355);
    packet(host, mixaddr, wire, audio_host_encode(wire, &s, AUDIO_VERSION_V5)); receive_audio(fd, now + 355);
    assert(state.count == 3 && !state.apps[12].id && !streams[12].id && !plays(12, now + 355) && plays(2, now + 355));
    // Bad v5 states change nothing.
    s = with_apps(16, now + 356);
    size_t n = audio_host_encode(wire, &s, AUDIO_VERSION_V5);
    packet(host, mixaddr, wire, n - 12); wire[15] = 17; packet(host, mixaddr, wire, n);
    receive_audio(fd, now + 356);
    assert(state.count == 3);

    // new host / old mixer: plain READY only, so v4, which a 0.2.9 mixer takes.
    audio_host_ready(AUDIO_VERSION, 20);
    assert(audio_host_version(20.5) == AUDIO_VERSION);
    s = with_apps(8, now);
    n = audio_host_encode(wire, &s, audio_host_version(20.5));
    assert(old_mixer_takes_state(wire, n) && !memcmp(wire + offsetof(struct audio_state_v4, apps), s.apps, sizeof old.apps));
    // old host / new mixer READY is in check_ready. old / old is 0.2.9 itself.
    close(host); close(fd);
}

int main(void) {
    check_ready();
    check_encoding();
    check_pairs();
    puts("audio state v4/v5, READY negotiation and host/mixer pairs passed");
}
