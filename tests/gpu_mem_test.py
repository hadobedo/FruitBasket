#!/usr/bin/env python3
"""phoned's copies of the game's memory (host.c v2p .. dr_pixels) on a made-up game: its GPU memory (0x80000000000 up)
is only ever reached through its page tables, never by the debugger call, which stops the whole console on a page that
has no memory yet. Such a page is an error, a game that is stopped or closing is left alone, and all other memory goes
the way it did. Run from the repo root."""
import os, subprocess, sys
host = open('sdk/runtime/host.c', encoding='utf-8').read()
code = host[host.index('static uint64_t g_noent;'):host.index('static uint32_t rdw(')]
src = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "copy_bounds.h"
#define L(...) (logs++, printf(__VA_ARGS__), putchar('\n'))
static int logs;
// the console: 4 MB of memory behind the kernel's direct map
#define DMAP 0xffffb59300000000ull
static _Alignas(4096) uint8_t ram[4 << 20];
static int g_gsusp; static pid_t g_pid = 7; static uint64_t g_dmap = DMAP, g_cr3 = 0x1000;
static unsigned kwrites, proc_calls, mdbg_calls; static int mdbg_fail, leave_after = -1;
static uint8_t *phys(intptr_t k, size_t n) { uint64_t p = (uint64_t)k - DMAP; assert(p + n <= sizeof ram); return ram + p; }
static int kernel_copyin(const void *u, intptr_t k, size_t n) { kwrites++; memcpy(phys(k, n), u, n); return 0; }
static int kernel_copyout(intptr_t k, void *u, size_t n) { memcpy(u, phys(k, n), n); return 0; }
static uint64_t kernel_getlong(intptr_t k) { uint64_t v; memcpy(&v, phys(k, 8), 8); return v; }
static uint8_t heap_mem[0x40000]; enum { HEAP_AT = 0x20c180000 };
static int kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n) { (void)p; assert(!fb_gpu_range((uint64_t)a, n)); proc_calls++; memcpy(heap_mem + (a - HEAP_AT), b, n); return 0; }
static int kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n) { (void)p; assert(!fb_gpu_range((uint64_t)a, n)); proc_calls++; memcpy(b, heap_mem + (a - HEAP_AT), n); return 0; }
static int mdbg_copyin(pid_t p, const void *b, intptr_t a, size_t n) { (void)p; assert(!fb_gpu_range((uint64_t)a, n)); mdbg_calls++; if (mdbg_fail) return -1; memcpy(heap_mem + (a - HEAP_AT), b, n); return 0; }
static int mdbg_copyout(pid_t p, intptr_t a, void *b, size_t n) { (void)p; assert(!fb_gpu_range((uint64_t)a, n)); mdbg_calls++; if (mdbg_fail) return -1; memcpy(b, heap_mem + (a - HEAP_AT), n); return 0; }
struct kinfo_proc { int ki_pid, ki_stat; long ki_flag; };
static struct kinfo_proc proc = {7, 2, 0x10004000};
enum { CTL_KERN, KERN_PROC, KERN_PROC_PID };
static int sysctl(const int *mib, unsigned n, void *b, size_t *len, const void *x, size_t y) {
    (void)n; (void)x; (void)y; assert(mib[3] == 7); if (proc.ki_pid < 0) return -1;
    if (leave_after >= 0 && !leave_after--) proc.ki_flag |= 0x2000;
    memcpy(b, &proc, sizeof proc); *len = sizeof proc; return 0; }
''' + code + r'''
static void put(uint64_t at, uint64_t v) { memcpy(ram + at, &v, 8); }
#define TEX 0x804309b8000ull   // a texture's pixels as GTA places them
#define SW ((1ull << 52) | (1ull << 54))
int main(void) {
    // page tables: 0x1000 -> 0x2000 -> 0x3000 -> {a 2 MB page, a table at 0x4000}
    put(0x1000 + ((TEX >> 39) & 511) * 8, 0x2007); put(0x2000 + ((TEX >> 30) & 511) * 8, 0x3007);
    uint64_t big = TEX & ~0x1fffffull;
    put(0x3000 + ((big >> 21) & 511) * 8, 0x200087);                           // the 2 MB page at 2 MB
    uint64_t next = big + 0x200000; put(0x3000 + ((next >> 21) & 511) * 8, 0x4007);
    for (int i = 0; i < 32; i++) put(0x4000 + (uint64_t)i * 8, (0x100000ull + (uint64_t)i * 0x1000) | 7);
    static _Alignas(4096) uint8_t a[0x10000], b[0x10000]; for (size_t i = 0; i < sizeof a; i++) a[i] = (uint8_t)(i * 13 + (i >> 8) + 1);

    // pixels go in and come back, by the page tables alone
    assert(!dw_pixels(TEX, a, sizeof a) && !memcmp(ram + 0x200000 + (TEX & 0x1fffff), a, sizeof a));
    assert(!dr_pixels(TEX, b, sizeof b) && !memcmp(a, b, sizeof b));
    memset(b, 0, sizeof b); assert(!dr(TEX + 5, b, 9000) && !memcmp(b, a + 5, 9000));
    assert(!dw(next + 0x3ff0, a, 64) && !memcmp(ram + 0x103ff0, a, 64));        // over a small page's end
    assert(!proc_calls && !mdbg_calls && !logs);

    // a page with no memory yet, with and without the mapper's own bits: an error, nothing written, said a few times only
    uint64_t gone = next + 32 * 0x1000; unsigned w = kwrites;
    assert(dr(gone, b, 16) && dw_pixels(gone, a, 0x4000));
    put(0x4000 + 32 * 8, SW); assert(dr(gone, b, 16) && dw(gone, a, 16));
    uint64_t gone2 = big + 0x400000; assert(dr(gone2 + 0x4000, b, 16));
    put(0x3000 + ((gone2 >> 21) & 511) * 8, 0xe4); assert(dr(gone2 + 0x4000, b, 16) && dw(gone2 + 0x4000, a, 16));
    for (int i = 0; i < 50; i++) assert(dr(gone, b, 16));
    assert(kwrites == w && logs == 5 && !proc_calls && !mdbg_calls);
    // the game stopped, closing, or gone: not touched, also when that comes half-way
    w = kwrites; g_gsusp = 1; assert(dr(TEX, b, 16) && dw(TEX, a, 16)); g_gsusp = 0;
    proc.ki_flag |= 0x2000; assert(dw_pixels(TEX, a, sizeof a)); proc.ki_flag &= ~0x2000L;
    proc.ki_stat = 5; assert(dr(TEX, b, 16)); proc.ki_stat = 2;
    proc.ki_pid = -1; assert(dr(TEX, b, 16)); proc.ki_pid = 7;
    assert(kwrites == w);
    leave_after = 1; assert(dw_pixels(TEX, a, sizeof a) && kwrites - w == 4); proc.ki_flag &= ~0x2000L; leave_after = -1;

    // everything else as before: data by the process copy, our own buffers by the debugger call, pieces when that fails
    assert(!dw(HEAP_AT, a, 64) && !dr(HEAP_AT, b, 64) && !memcmp(a, b, 64) && proc_calls == 2 && !mdbg_calls);
    assert(!dw_pixels(HEAP_AT, a, sizeof a) && !dr_pixels(HEAP_AT, b, sizeof b) && !memcmp(a, b, sizeof b) && mdbg_calls == 2);
    mdbg_fail = 1; proc_calls = 0; assert(!dw_pixels(HEAP_AT, a, sizeof a) && proc_calls >= 16);

    // the range itself
    assert(fb_gpu_range(TEX, 1) && fb_gpu_range(FB_GPU_LO, 1) && !fb_gpu_range(FB_GPU_LO - 8, 8) && fb_gpu_range(FB_GPU_LO - 8, 9));
    assert(!fb_gpu_range(0xf000000000ull, 0x1000) && !fb_gpu_range(FB_GPU_HI, 1) && !fb_gpu_range(TEX, 0) && !fb_gpu_range(HEAP_AT, 0x10000));
    puts("gpu memory: passed");
    return 0;
}
'''
os.makedirs('tests/build', exist_ok=True)
open('tests/build/gpu_mem_test.c', 'w').write(src)
subprocess.check_call(['cc', '-O1', '-g', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-misleading-indentation', '-fsanitize=address,undefined', '-Isdk/runtime',
                       '-o', 'tests/build/gpu_mem_test', 'tests/build/gpu_mem_test.c'])
sys.exit(subprocess.call(['tests/build/gpu_mem_test']))
