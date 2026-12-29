// Negotiate separate TV and controller samples. Legacy v7 has only one stereo bus.
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "audio_out.h"
#include "audio_proto.h"
#include "spk_proto.h"
#ifndef AUDIO_DIR
#define AUDIO_DIR "/data/fruitbasket/audiod"
#endif
#if defined(__FreeBSD__) || defined(AUDIO_INJECT)   // (AUDIO_INJECT: tests/shellui_turn_test.py)
#include <stdarg.h>
#include <stdio.h>
#include "inject.h"
#include "shellui_turn.h"
#endif

static int speaker = -1;
static unsigned route;
static uint32_t version;

static int send_all(const void *data, size_t len) {
    const char *p = data;
    while (len) {
        ssize_t n = send(speaker, p, len, MSG_NOSIGNAL);
        if (n <= 0) return -1;
        p += n;
        len -= n;
    }
    return 0;
}
static int command(unsigned type, unsigned value) {
    struct spk_hdr h = { SPK_MAGIC, type, value };
    return send_all(&h, sizeof h);
}
static int query(unsigned type, uint32_t *value) {
    return command(type, type == SPK_HELLO ? SPK_VERSION : 0) || recv(speaker, value, sizeof *value, MSG_WAITALL) != sizeof *value;
}
static int wait_depth(unsigned limit) {
    uint32_t start = audio_ms(), depth;
    do {
        if (query(SPK_STAT, &depth)) return -1;
        if (depth <= limit) return 0;
        usleep(1500);
    } while (audio_ms() - start < 500);
    return -1;
}
static int submit(const int16_t *pcm, unsigned frames) {
    return command(SPK_PCM, frames * 4) || send_all(pcm, frames * 4);
}

static int speaker_connect(void) {
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(SPK_PORT),
                                .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    struct timeval timeout = { 1, 0 };
    int one = 1;
    // v7 starts at 4800 frames. Prime with silence before advertising readiness.
    static const int16_t silence[2 * 19 * AUDIO_BLOCK];
    speaker = socket(AF_INET, SOCK_STREAM, 0);
    route = SPK_TV;
    if (speaker < 0) return -1;
    if (setsockopt(speaker, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) ||
        setsockopt(speaker, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout) ||
        setsockopt(speaker, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one) ||
        connect(speaker, (struct sockaddr *)&addr, sizeof addr) ||
        query(SPK_HELLO, &version) || (version != 7 && version != SPK_VERSION)) goto fail;
    if (version == 8) route = SPK_TV | SPK_PAD;
    if (command(SPK_FLUSH, 0) || command(SPK_ROUTE, route) ||
        (version == 7 && submit(silence, 19 * AUDIO_BLOCK)) || wait_depth(768)) goto fail;
    return 0;
fail:
    close(speaker);
    return -1;
}

void audio_out_close(void) {
    if (speaker < 0) return;
    command(SPK_ROUTE, 0); close(speaker); speaker = -1;
}

int audio_out_write(const int16_t tv[2 * AUDIO_BLOCK], const int16_t pad[AUDIO_BLOCK]) {
    if (version == 8) {
        int16_t buses[3 * AUDIO_BLOCK];
        for (int i = 0; i < AUDIO_BLOCK; i++) {
            buses[3*i] = tv[2*i];
            buses[3*i+1] = tv[2*i+1];
            buses[3*i+2] = pad[i];
        }
        if (command(SPK_BUSES, sizeof buses) || send_all(buses, sizeof buses) || wait_depth(768)) goto fail;
        return 0;
    }
    int stereo = 0, mono = 0, shared = 1;
    for (int i = 0; i < AUDIO_BLOCK; i++) {
        stereo |= tv[2*i] | tv[2*i+1];
        mono |= pad[i];
        // Applying gain before or after downmix can round one sample unit apart.
        int diff = (tv[2*i] + tv[2*i+1]) / 2 - pad[i];
        if (diff < -1 || diff > 1) shared = 0;
    }
    // v7 has one stereo bus. Prefer TV over leaking unrelated audio onto either output.
    unsigned next = stereo ? (mono && shared ? SPK_TV | SPK_PAD : SPK_TV) : mono ? SPK_PAD : route;
    int16_t both[2 * AUDIO_BLOCK];
    if (!stereo && mono) {
        for (int i = 0; i < AUDIO_BLOCK; i++) both[2*i] = both[2*i+1] = pad[i];
        tv = both;
    }
    // Route applies to already queued samples too.
    if (next != route) {
        if (wait_depth(0) || command(SPK_ROUTE, next)) goto fail;
        route = next;
    }
    if (!submit(tv, AUDIO_BLOCK) && !wait_depth(768)) return 0;
fail:
    close(speaker);
    return -1;
}

#if defined(__FreeBSD__) || defined(AUDIO_INJECT)
// Starting the speaker service (FruityMusic's, src/spk/spk.c ensure()): it is injected into SceShellUI (inject.c: ShellUI
// is held a few ms), only while no game runs (a failure mid-game would take the game down). Mid-game we only
// connect. An older v7 service (single client) is replaced by v8 the same way, also only with no game running.
extern const uint8_t spk_service_elf[];
void kwrap_lock(void) {}     // audiod injects from its only thread
void kwrap_unlock(void) {}
static void say(const char *fmt, ...) {
    FILE *f = fopen(AUDIO_DIR "/audiod.log", "a"); if (!f) return;
    va_list ap; va_start(ap, fmt); fprintf(f, "[%u ms] ", audio_ms()); vfprintf(f, fmt, ap); va_end(ap); fputc('\n', f); fclose(f);
}
// ShellUI is left alone this long after a game closes. It is busy then, and FruityMusic's radio, which ends with the game,
// loads the service on its way out: both at once froze the home screen for good.
#define GAME_CLOSED_MS 20000
static uint32_t g_injected; static int g_injects;   // one try per 30 s, 6 a run
// Only v8 is used: v7 (FruityMusic 0.2.3 and older start it) takes one client, and using it cut FruityMusic's own
// music off (and FruityMusic cut ours). A v7 one is replaced once no game runs (a closing game stays listed a moment:
// we retry); FruityMusic 0.2.3 is happy with v8 (it answers its legacy hello as v7 and mixes it with us).
uint32_t audio_out_inject_after;
int audio_out_midgame;
int audio_out_open(void) {
    int game = inj_find("eboot.bin") > 0;
    static uint32_t game_seen; static int games, said_busy;
    if (game) { games = 1; game_seen = audio_ms(); }
    if (!speaker_connect()) {
        if (version >= 8) return 0;
        close(speaker); speaker = -1;
        if (game) return -1;
        if (!speaker_connect()) {   // (a fresh connection: the hello above made us its client)
            say("speaker service v%u: replacing it with v8 (no game running)", version);
            command(SPK_QUIT, 0); close(speaker); speaker = -1; usleep(300000);
        }
    }
    if ((game && !audio_out_midgame) || g_injects >= 6 || (g_injects && audio_ms() - g_injected < 30000)) return -1;
    pid_t pid = inj_find("SceShellUI");
    if (pid <= 0) { say("SceShellUI not found"); return -1; }
    // Once per ShellUI (store #19): a speaker service we started is still in it when its connection drops, as when the
    // PS5 goes into Rest Mode. Attaching to ShellUI then (the log: "Speaker disconnected", then at once "no attach
    // stop") left the PS5 unable to wake. A new ShellUI (a new pid) gets a new service; this one is only reconnected to.
    static pid_t injected_pid;
    if (pid == injected_pid) return -1;
    // Rest Mode restarts ShellUI on its way down: a service started in the new one 2 s after the speaker dropped left
    // ShellUI stopped mid-attach when the PS5 slept, and it woke with no picture. Held a minute after a drop (audiod.c).
    if (audio_out_inject_after && (int32_t)(audio_ms() - audio_out_inject_after) < 0) return -1;
    if (!game && games && audio_ms() - game_seen < GAME_CLOSED_MS) return -1;
    // one load at a time (shellui_turn.h); an older FruityMusic doesn't take turns, but shows as attached to ShellUI.
    // Neither uses up one of our tries: we're back in 2 s, and connect to the service if theirs came up
    int turn = shellui_turn_take();
    if (turn < 0 || inj_traced("SceShellUI")) {
        shellui_turn_leave(turn);
        if (!said_busy++) say("another program is in SceShellUI: waiting for it");
        return -1;
    }
    said_busy = 0;
    if (!speaker_connect()) { if (version >= 8) { shellui_turn_leave(turn); return 0; } close(speaker); speaker = -1; }   // (up since we looked)
    if (game) { audio_out_midgame = 0; say("after Rest Mode: one try with the game open"); }
    g_injects++; g_injected = audio_ms();
    say("starting the speaker service in SceShellUI (pid %d)", (int)pid);
    if (inj_run(pid, spk_service_elf, say)) { say("could not start the speaker service"); shellui_turn_leave(turn); return -1; }
    injected_pid = pid;
    for (int i = 0; i < 30; i++) { usleep(100000); if (!speaker_connect() && version >= 8) { shellui_turn_leave(turn); return 0; } }
    shellui_turn_leave(turn);
    say("the speaker service did not come up");
    return -1;
}
#else
int audio_out_open(void) { return speaker_connect(); }
#endif
