// An object the game just made for us can look dead for a moment: the game's garbage collector moves objects and rewrites
// their handle entries while phoned reads them from outside. Giving up on one look cost a whole game its second home page
// or its lists (13.60, 2026-12-31, with mods loaded: the entry logged right after the failed look was fine). So a made
// object is looked at again for LOOK_S before it counts as failed. One at a time is made (AREQ), so one timer is enough.
// GPL-3.0-or-later; see the repository LICENSE.
#pragma once
#define LOOK_S 2.0
static double g_lookt; static int g_looks;
static inline int look_again(double t) {   // a failed look at time t: 1 = look again later, 0 = that was the last one
    if (!g_looks || t < g_lookt || t - g_lookt > 2 * LOOK_S) { g_lookt = t; g_looks = 1; return 1; }   // (or left by an earlier game)
    g_looks++;
    if (t - g_lookt < LOOK_S) return 1;
    g_looks = 0; return 0;
}
static inline int look_done(void) { int n = g_looks; g_looks = 0; return n; }   // a good look: how many failed before it
