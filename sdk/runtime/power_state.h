// The PS5's own power state (the event flag kstuff-ng reads too): 1000 awake, 500 going to or in standby with the main
// SoC still on, 300 about 1 s before it sleeps (4.51, seen in the system log). -1: not readable.
#pragma once
#include <stdint.h>
int sceKernelOpenEventFlag(int64_t *flag, const char *name);
int sceKernelPollEventFlag(int64_t flag, uint64_t bits, uint32_t mode, uint64_t *out);
#define POWER_AWAKE 1000
#define POWER_STANDBY 500
static int power_state(void) {
    static int64_t f = -1; uint64_t v = 0;
    if (f < 0 && sceKernelOpenEventFlag(&f, "SceSystemStateMgrInfo") < 0) { f = -1; return -1; }
    if (sceKernelPollEventFlag(f, UINT64_MAX, 2, &v) < 0) return -1;
    return (int)(v & 0xffff);
}
