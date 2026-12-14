#!/usr/bin/env python3
"""area.asm (area names on every entry, 0.2.10) run on the PC: its two 8-byte immediates (the game's unlock setter,
AP_CTL) point at a fake setter and a buffer. Checks: the setter's own answer when off, a known area shown once and
then quiet within the window, a newly unlocked area always shown, 8 recent areas kept, and AP_CTL agrees with host.c.
Run from the repo root (nasm, cc, x86-64)."""
import os, re, subprocess, sys
os.makedirs('tests/build', exist_ok=True)
subprocess.check_call(['nasm', '-f', 'bin', 'sdk/runtime/area.asm', '-o', 'tests/build/area.bin'])
code = open('tests/build/area.bin', 'rb').read()
host = open('sdk/runtime/host.c').read()
ctl = int(re.search(r'CTL_VA\s+equ\s+(0x[0-9a-f]+)', open('sdk/runtime/ctl.inc').read()).group(1), 16)
ap = ctl + int(re.search(r'#define AP_CTL\s+\(CTL \+ (0x[0-9a-f]+)\)', host).group(1), 16)
for imm in (0x5873f90, ap):
    assert code.count(imm.to_bytes(8, 'little')) == 1, ('immediate', hex(imm))
c = r'''#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
static const unsigned char CODE[] = {%s};
static uint8_t ap[0xa0]; static int setter_ret, setter_calls; static uint64_t setter_rsi;
uint64_t fake_setter(void *rdi, uint64_t rsi) { setter_calls++; setter_rsi = rsi; return 0xabcd00 | setter_ret; }
#define CHECK(x) do { if (!(x)) { printf("FAIL line %%d: %%s\n", __LINE__, #x); return 1; } } while (0)
int main(void) {
    uint8_t *m = mmap(0, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED) return 2;
    memcpy(m, CODE, sizeof CODE);
    uint64_t s = 0x5873f90, a = %#xull, fs = (uint64_t)fake_setter, fa = (uint64_t)ap;
    for (unsigned i = 0; i + 8 <= sizeof CODE; i++) { if (!memcmp(m + i, &s, 8)) memcpy(m + i, &fs, 8); else if (!memcmp(m + i, &a, 8)) memcpy(m + i, &fa, 8); }
    uint64_t (*cave)(void *, uint64_t) = (void *)m;
    uint8_t entry[0xd0]; uint32_t h = 0x929d2ead; memcpy(entry, &h, 4);
    #define RUN() ((int)(cave(0, (uint64_t)(entry + 8)) & 0xff))
    #define SHOWN (*(uint32_t *)(ap + 4))
    #define QUIET (*(uint32_t *)(ap + 0x14))
    /* off (a reset control block): the setter's answer, as it was */
    setter_ret = 0; CHECK(RUN() == 0 && setter_calls == 1 && setter_rsi == (uint64_t)(entry + 8));
    setter_ret = 1; CHECK(RUN() == 1 && SHOWN == 0);
    /* on, a long window: a known area once, then quiet */
    *(uint32_t *)ap = 1; *(uint64_t *)(ap + 8) = ~0ull >> 1; setter_ret = 0;
    CHECK(RUN() == 1 && SHOWN == 1 && *(uint32_t *)(ap + 0x20) == h);
    CHECK(RUN() == 0 && QUIET == 1 && setter_calls == 4);
    /* the same area as the last call, past the window: still quiet (an outer level came and went) */
    *(uint64_t *)(ap + 8) = 1; CHECK(RUN() == 0 && RUN() == 0); *(uint64_t *)(ap + 8) = ~0ull >> 1;
    /* newly unlocked: always the game's card */
    setter_ret = 1; CHECK(RUN() == 1 && SHOWN == 2); setter_ret = 0;
    /* another area: its own slot, shown */
    uint32_t h2 = 0x8cdbac58; memcpy(entry, &h2, 4); CHECK(RUN() == 1 && *(uint32_t *)(ap + 0x30) == h2);
    memcpy(entry, &h, 4); CHECK(RUN() == 0);
    /* 8 others push it out: shown again */
    for (uint32_t k = 1; k <= 8; k++) { uint32_t x = 0x1000 + k; memcpy(entry, &x, 4); CHECK(RUN() == 1); }
    memcpy(entry, &h, 4); CHECK(RUN() == 1);
    /* a short window: shown again once it passed, after another area */
    *(uint64_t *)(ap + 8) = 1; memcpy(entry, &h2, 4); CHECK(RUN() == 1); memcpy(entry, &h, 4); CHECK(RUN() == 1);
    CHECK(RUN() == 0);   /* (but not twice in a row) */
    puts("area: all passed"); return 0;
}
''' % (','.join(str(b) for b in code), ap)
open('tests/build/area_test.c', 'w').write(c)
subprocess.check_call(['cc', '-O1', '-Wall', '-o', 'tests/build/area_test', 'tests/build/area_test.c'])
sys.exit(subprocess.call(['tests/build/area_test']))
