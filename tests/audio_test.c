#include <assert.h>
#include <stdio.h>
#include <netinet/in.h>
#include "audio_proto.h"

// Ephemeral ports keep these tests independent of other services and test runs.
static unsigned host_port, audio_port;
#undef PH_PORT
#undef AUDIO_PORT
#define PH_PORT host_port
#define AUDIO_PORT audio_port
#define main audiod_main
#include "../sdk/audiod/audiod.c"
#undef main
static int g_reg = 1, g_sock;
static uint32_t g_caps, g_app_id = 42, g_token = 7;
static struct sockaddr_in g_host;
#include "audio_client.inc"

static int16_t tv[2 * AUDIO_BLOCK], pad[AUDIO_BLOCK];
int audio_out_open(void) { assert(0 && "duplicate reached speaker"); return -1; }
int audio_out_write(const int16_t stereo[2 * AUDIO_BLOCK], const int16_t mono[AUDIO_BLOCK]) {
    memcpy(tv, stereo, sizeof tv); memcpy(pad, mono, sizeof pad);
    return 0;
}
static void silent(void) {
    for (int i = 0; i < AUDIO_BLOCK; i++) assert(!tv[2*i] && !tv[2*i+1] && !pad[i]);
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
int main(void) {
    assert(phone_audio_open(PHONE_AUDIO_TV) == -1);
    assert(phone_audio_write(-1, NULL, 1) == -1 && phone_audio_pause(-1, 1) == -1 && phone_audio_close(-1) == -1);
    struct sockaddr_in app, dest;
    int host = listener(&g_host), fd = listener(&dest);
    host_port = ntohs(g_host.sin_port); audio_port = ntohs(dest.sin_port);
    assert(audiod_main() == 1);  // already bound, must exit before connecting
    g_sock = listener(&app);
    uint32_t now = audio_ms();
    struct audio_state cfg = { .h = { AUDIO_VERSION, AUDIO_STATE, 0, now }, .volume = 100, .phone = 1,
        .apps = {{42, 7, app.sin_port, 1, 0, 100}, {43, 8, 123, 0, 1, 100}} };
    packet(host, dest, &cfg, sizeof cfg);
    g_caps = PH_CAP_AUDIO;
    assert(phone_audio_open(0) == -1 && phone_audio_open(13) == -1);
    int h = phone_audio_open(PHONE_AUDIO_TV | PHONE_AUDIO_PAD);
    assert(h > 0 && phone_audio_open(1) == -1);
    int16_t pcm[1024] = {30000, -20000};
    assert(phone_audio_write(h, pcm, 513) == 512);
    now = audio_ms(); receive_audio(fd, now);
    struct audio_packet p = { .h = { AUDIO_VERSION, AUDIO_PCM, 1, now }, .app = 43, .token = 8,
        .stream = 1, .seq = 1, .flags = PHONE_AUDIO_TV | PHONE_AUDIO_BACKGROUND, .pcm = {10000, -20000} };
    enqueue(&p, 123, now);
    mix(now); silent(); mix(now); silent(); mix(now);
    assert(tv[0] == 32767 && tv[1] == -32768 && pad[0] == 5000);
    mix(now); silent();
    assert(!phone_audio_pause(h, 1) && !phone_audio_write(h, pcm, 1));
    assert(!phone_audio_pause(h, 0) && phone_audio_write(h, pcm, 1) == 1);
    assert(!phone_audio_close(h) && phone_audio_write(h, pcm, 1) == -1);
    now = audio_ms(); receive_audio(fd, now);
    for (int i = 0; i < 4; i++) { mix(now); silent(); }

    // Old sequence, wrong registration, wrong source, short packet and stale timestamp.
    p.app = 42; p.token = 7; p.seq = 1; p.flags = PHONE_AUDIO_TV;
    size_t n = offsetof(struct audio_packet, pcm) + 4;
    packet(g_sock, dest, &p, n);
    p.seq = 100; p.token++; packet(g_sock, dest, &p, n); p.token--;
    packet(host, dest, &p, n); packet(g_sock, dest, &p, n - 1);
    p.h.ms = now - 33; packet(g_sock, dest, &p, n);
    receive_audio(fd, now);
    assert(!streams[0].active);

    cfg.apps[0].shown = 0; cfg.volume = cfg.apps[0].volume = 50; cfg.pad_ms = 5;
    set_state(&cfg);
    enqueue(&p, app.sin_port, now); assert(!streams[0].active);
    p.flags = PHONE_AUDIO_PHONE_SHOWN | PHONE_AUDIO_TV | PHONE_AUDIO_PAD;
    p.seq++; enqueue(&p, app.sin_port, now);
    mix(now); silent(); mix(now); silent(); mix(now);
    assert(tv[0] == 2500 && tv[1] == -5000 && !pad[0] && pad[240] == -1250);
    // After a full ring turn, the old impulse must not leak into a new prime.
    for (int i = 0; i < 97; i++) { mix(now); silent(); }
    p.seq++; enqueue(&p, app.sin_port, now);
    mix(now); silent(); mix(now); silent();
    cfg.phone = 0; set_state(&cfg);
    p.seq++; enqueue(&p, app.sin_port, now); assert(!streams[0].active);
    p.flags = PHONE_AUDIO_BACKGROUND | PHONE_AUDIO_TV;
    p.seq++; enqueue(&p, app.sin_port, now); assert(!streams[0].active);
    cfg.apps[0].background = 1; cfg.tv_ms = 500; set_state(&cfg);
    p.seq++; enqueue(&p, app.sin_port, now);
    for (int i = 0; i < 95; i++) { mix(now); silent(); }
    mix(now); assert(tv[192 * 2] == 2500);
    p.seq++; enqueue(&p, app.sin_port, now);
    cfg.apps[0].background = 0; set_state(&cfg);
    cfg.apps[0].background = 1; set_state(&cfg);
    for (int i = 0; i < 100; i++) { mix(now); silent(); }
    p.seq++; enqueue(&p, app.sin_port, now);
    cfg.h.ms = now + 601; set_state(&cfg); mix(now + 601); silent();
    assert(!streams[0].active);
    p.seq++; enqueue(&p, app.sin_port, now + 601);
    mix(now + 952); silent(); assert(!state.h.version && !streams[0].active);
    // A burst larger than the queue keeps only fresh audio. Replacing the app revokes it.
    cfg.tv_ms = 0; cfg.h.ms = now; set_state(&cfg);
    p.h.frames = AUDIO_MAX;
    for (int i = 1; i <= 3; i++) {
        p.pcm[0] = 1000 * i; p.seq++; enqueue(&p, app.sin_port, now);
    }
    mix(now); silent(); mix(now); silent(); mix(now); assert(tv[0] == 750);
    cfg.apps[0].token++; set_state(&cfg);
    p.seq++; enqueue(&p, app.sin_port, now); assert(!streams[0].active);
    puts("audio client, UDP, mixing, policy, delay and timeouts passed");
}
