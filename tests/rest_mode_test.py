#!/usr/bin/env python3
"""phoned and Rest Mode (host.c rest_tick, store #19): a jump in the clock (the PS5 slept) keeps every app and holds the
ELF loader for 20 s; a stopped game is left alone (the pass skipped, no reads) until it runs again, then 3 s more,
with the loader held 20 s. Run from the repo root: python3 tests/rest_mode_test.py (clang)"""
import os, subprocess
out = os.path.abspath('tests/build'); os.makedirs(out, exist_ok=True)
host = open('sdk/runtime/host.c').read()
sec = host[host.index('// Each pass, first (store #19).'):host.index('// First run of a new version:')]
c = r'''#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#define L(...) (printf(__VA_ARGS__), printf("\n"))
#define NAPPS 4
#define CTL_KERN 1
#define KERN_PROC 14
#define KERN_PROC_PID 1
struct kinfo_proc { int ki_stat; long ki_flag; };
struct app { int used; double heard; };
static struct app A[NAPPS], g_stage[NAPPS];
static pid_t g_pid = -1; static uint64_t g_cr3 = 0x1000;
static int g_gsusp; static double g_quiet;
static int g_stat = 2; static long g_flag = 0x10014080; static int g_reads;
static int sysctl(int *m, unsigned n, void *b, size_t *len, void *x, size_t y) {
    (void)m; (void)n; (void)x; (void)y; struct kinfo_proc k = { g_stat, g_flag }; memcpy(b, &k, sizeof k); *len = sizeof k; return 0; }
static uint64_t proc_cr3(pid_t pid) { (void)pid; g_reads++; return g_gsusp ? 0 : 0x2000; }
static void usleep(int us) { (void)us; }
%s
#define CHECK(c) do { if (!(c)) { printf("FAIL line %%d: %%s\n", __LINE__, #c); return 1; } } while (0)
int main(void) {
    A[0].used = 1; A[0].heard = 100; g_stage[1].used = 1; g_stage[1].heard = 100;
    CHECK(rest_tick(100) == 0 && g_quiet == 0);
    CHECK(rest_tick(100.02) == 0 && g_quiet == 0);            /* a normal pass */
    CHECK(rest_tick(105) == 0 && g_quiet == 0);               /* a long pass (launches) is no sleep */
    CHECK(rest_tick(160) == 0);                                /* slept a minute, no game */
    CHECK(g_quiet == 180 && A[0].heard == 160 && g_stage[1].heard == 160);
    CHECK(A[2].heard == 0);                                    /* (unused slots untouched) */
    g_pid = 77;
    CHECK(rest_tick(200) == 0 && !g_gsusp);                    /* the game runs */
    g_stat = 4; g_flag = 0x10024080;
    CHECK(rest_tick(200.2) == 1 && g_gsusp && A[0].heard == 200.2);   /* stopped: skipped, apps kept */
    CHECK(rest_tick(202) == 1 && g_gsusp && g_reads == 0);
    g_stat = 2; g_flag = 0x10014080;
    CHECK(rest_tick(202.2) == 1 && !g_gsusp && g_quiet == 222.2);     /* runs again: 3 s more */
    CHECK(rest_tick(205.1) == 1);
    CHECK(rest_tick(205.3) == 0 && g_reads == 1 && g_cr3 == 0x2000);   /* back, page tables read again */
    CHECK(rest_tick(205.4) == 0 && g_reads == 1);
    g_flag = 0x10024080;                                       /* P_STOPPED_SIG alone counts */
    CHECK(rest_tick(205.6) == 1 && g_gsusp);
    g_pid = -1;
    CHECK(rest_tick(205.7) == 0 && !g_gsusp);                  /* the game gone: nothing held */
    printf("rest mode: ok\n"); return 0;
}
''' % sec
open(out + '/rest_mode_test.c', 'w').write(c)
subprocess.run(['clang', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-o', out + '/rest_mode_test', out + '/rest_mode_test.c'], check=True)
subprocess.run([out + '/rest_mode_test'], check=True)
