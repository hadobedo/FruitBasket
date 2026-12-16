// owned_host_link_provider.h - a test provider for host.c's owned portrait section (FB_OWNED_PORTRAIT_PROVIDER), used
// by tests/owned_host_link_test.c on the desktop and by tests/owned_host_link_test.py's guarded cross-build (it only
// has to compile there). It shows the boundary a real provider meets: host.c includes it after owned_surface_host.h
// and asks fb_owned_provider(now) once per loop. Nothing here touches a game.
//
// It keeps no copy of the snapshot: it checks the tiles against their hashes at submit (the buffer stays the host's,
// untouched until release) and confirms them all on the next poll. The test steers it with owned_link_* below.
#pragma once

static struct owned_link_ctl {
    int on;                // fb_owned_provider: 0 none, 1 provider A, 2 provider B (a different one: a swap)
    int busy, refuse, lose;// submit answers busy this many times / refuses; poll says lost
    int submits[3], releases[3], polls[3], bad;   // per provider (index 1, 2)
    int held[3];           // gen held per provider (0: none)
    char slug[24];         // the last submit's app
} owned_link;
static int owned_link_submit(void *ctx, int stage, const char *slug, uint32_t gen, const uint8_t *tiles) {
    int w = (int)(intptr_t)ctx;
    if (stage != 0) owned_link.bad++;   // (one global set of names: one stage)
    if (owned_link.refuse) return -1;
    if (owned_link.busy > 0) { owned_link.busy--; return OWS_P_BUSY; }
    if (owned_link.held[w]) owned_link.bad++;   // (released before the next one)
    owned_link.submits[w]++; owned_link.held[w] = (int)gen;
    for (size_t i = 0; i + 1 < sizeof owned_link.slug && slug[i]; i++) { owned_link.slug[i] = slug[i]; owned_link.slug[i + 1] = 0; }
    (void)tiles;
    return OWS_P_OK;
}
static int owned_link_poll(void *ctx, int stage, uint32_t gen) {
    int w = (int)(intptr_t)ctx; (void)stage;
    owned_link.polls[w]++;
    if (owned_link.held[w] != (int)gen) owned_link.bad++;
    return owned_link.lose ? -1 : (int)OWS_ALL;
}
static void owned_link_release(void *ctx, int stage, uint32_t gen) {
    int w = (int)(intptr_t)ctx; (void)stage;
    if (owned_link.held[w] != (int)gen) owned_link.bad++;
    owned_link.releases[w]++; owned_link.held[w] = 0;
}
static const struct ows_provider owned_link_a = { owned_link_submit, owned_link_poll, owned_link_release, (void *)(intptr_t)1 };
static const struct ows_provider owned_link_b = { owned_link_submit, owned_link_poll, owned_link_release, (void *)(intptr_t)2 };
static const struct ows_provider *fb_owned_provider(double now) {
    (void)now;
    return owned_link.on == 1 ? &owned_link_a : owned_link.on == 2 ? &owned_link_b : NULL;
}
