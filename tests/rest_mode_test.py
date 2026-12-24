#!/usr/bin/env python3
"""phoned and Rest Mode (host.c rest_tick, store #19): a jump in the clock (the PS5 slept) keeps every app and holds the
ELF loader for 20 s; a stopped game is left alone (the pass skipped, no reads) until it runs again, then 3 s more
after a stop of 1 s or more, with the loader held 20 s after one of 5 s or more, for that game only. rest_due: phoned leaves on the way to Rest Mode, never at start or when the state can't be read;
rest_leave ends the running apps and payloads and starts the waker. Run from the repo root: python3 tests/rest_mode_test.py (clang)"""
import os, subprocess
out = os.path.abspath('tests/build'); os.makedirs(out, exist_ok=True)
host = open('sdk/runtime/host.c').read()
sec = host[host.index('static int rest_due(double t)'):host.index('// First run of a new version:')]
c = r'''#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#include "../../sdk/runtime/power_state.h"
#define FB_APPS "tests/build/rest_apps"
#define OWNER "tests/build/rest_apps/owner.phoned"
#define REST_WAKER "waker"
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
static void nap(int us) { (void)us; }
#define usleep nap
static int g_state = 500, g_run = 1, g_sent;
#define power_state() g_state
static char *fb_slurp(const char *p, size_t max, size_t *n) { FILE *f = fopen(p, "r"); if (!f) return NULL; char *b = calloc(1, max + 1); size_t k = fread(b, 1, max, f); fclose(f); if (n) *n = k; return b; }
static int fb_put(const char *p, const void *b, size_t n) { FILE *f = fopen(p, "w"); if (!f) return -1; fwrite(b, 1, n, f); return fclose(f); }
static void fb_json_str(const char *j, const char *k, char *o, size_t n) { char q[40]; snprintf(q, sizeof q, "\"%%s\":\"", k); o[0] = 0; const char *a = j ? strstr(j, q) : NULL; if (!a) return; a += strlen(q); size_t l = strcspn(a, "\""); if (l < n) { memcpy(o, a, l); o[l] = 0; } }
static void *app_run(const char *s) { return !strcmp(s, "app1") ? &A[0] : NULL; }
static int fb_running(const char *r) { return !strcmp(r, "stuck") || (!strcmp(r, "udp 1") && access(FB_APPS "/pay/stop", F_OK)) || (!strncmp(r, "name k", 6) && g_run); }
static char g_killed[64];
static int fb_kill(const char *r) { snprintf(g_killed, sizeof g_killed, "%%s", r); g_run = 0; return 1; }
static int elf_send(const char *p) { if (g_quiet || strcmp(p, REST_WAKER)) return -5; g_sent++; return 0; }
static int is(const char *p, const char *w) { char *b = fb_slurp(p, 64, NULL); int r = b && !strcmp(b, w); free(b); return r; }
%s
#define CHECK(c) do { if (!(c)) { printf("FAIL line %%d: %%s\n", __LINE__, #c); return 1; } } while (0)
int main(void) {
    CHECK(!rest_due(10));                                      /* sent on the way to sleep: awake wasn't seen */
    g_state = -1; CHECK(!rest_due(11)); g_state = 0; CHECK(!rest_due(12));
    g_state = 1000; CHECK(!rest_due(13)); g_state = -1; CHECK(!rest_due(14));
    g_state = 500; CHECK(!rest_due(14.2)); CHECK(rest_due(14.6)); g_state = 300; CHECK(rest_due(16));
    g_pid = 77; g_quiet = 30; rest_leave();                    /* a game open: the "kill" one's process ended, its stop file not made */
    CHECK(g_sent == 1 && !g_run && !strcmp(g_killed, "name k; lock x; ") && access(FB_APPS "/kill/booted", F_OK));
    fb_put(FB_APPS "/pay/booted", "1", 1); fb_put(FB_APPS "/kill/booted", "1", 1); g_pid = -1; g_sent = 0; g_run = 1;
    g_quiet = 30; rest_leave();
    CHECK(g_sent == 1 && is(OWNER, "rest-mode"));
    CHECK(!strcmp(g_killed, "name k; lock x; stop /y"));         /* no game: asked by its stop file */
    CHECK(is(FB_APPS "/app1/owner", "rest-mode") && access(FB_APPS "/idle/owner", F_OK));
    CHECK(access(FB_APPS "/kill/booted", F_OK) && !access(FB_APPS "/kill/rested", F_OK) && !g_run);
    CHECK(access(FB_APPS "/pay/booted", F_OK) && !access(FB_APPS "/pay/rested", F_OK));
    CHECK(!access(FB_APPS "/nostop/booted", F_OK) && access(FB_APPS "/nostop/rested", F_OK));
    g_quiet = 0;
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
    CHECK(rest_tick(206) == 1 && g_gsusp && g_reads == 0);
    g_stat = 2; g_flag = 0x10014080;
    CHECK(rest_tick(206.2) == 1 && !g_gsusp && g_quiet == 226.2);     /* runs again after a long stop: 3 s more, the loader held */
    CHECK(rest_tick(209.1) == 1);
    CHECK(rest_tick(209.3) == 0 && g_reads == 1 && g_cr3 == 0x2000);   /* back, page tables read again */
    CHECK(rest_tick(209.4) == 0 && g_reads == 1);
    g_flag = 0x10024080;                                       /* P_STOPPED_SIG alone counts */
    CHECK(rest_tick(209.6) == 1 && g_gsusp);
    g_pid = -1;
    CHECK(rest_tick(209.7) == 0 && !g_gsusp && g_quiet == 0);  /* the game gone: nothing held for the next one */
    g_pid = 78; g_flag = 0x10014080; CHECK(rest_tick(212) == 0);
    g_flag = 0x10024000; CHECK(rest_tick(212.2) == 1);         /* FGNG's stop at a start: some ms */
    g_flag = 0x10014080; CHECK(rest_tick(212.4) == 0 && !g_gsusp && g_quiet == 0 && g_reads == 2);   /* back at once, the loader not held */
    g_flag = 0x10024080; CHECK(rest_tick(214) == 1);           /* closing: 2 s */
    CHECK(rest_tick(216) == 1);
    g_flag = 0x10014080; CHECK(rest_tick(216.2) == 1 && !g_gsusp && g_quiet == 0);
    g_pid = -1; CHECK(rest_tick(217) == 0 && g_quiet == 0);
    CHECK(rest_tick(300) == 0 && g_quiet == 320 && rest_tick(301) == 0 && g_quiet == 320);   /* a real sleep, no game: held to its end */
    printf("rest mode: ok\n"); return 0;
}
''' % sec
import shutil
apps = out + '/rest_apps'; shutil.rmtree(apps, ignore_errors=True)
for n, j in {'app1': '"kind":"app"', 'idle': '"kind":"app"', 'pay': '"kind":"payload","running":"udp 1","stop":"clean"',
             'kill': '"kind":"payload","running":"name k; lock x; stop /y","stop":"kill"', 'nostop': '"kind":"payload","running":"stuck"'}.items():
    os.makedirs(apps + '/' + n); open(apps + '/' + n + '/app.json', 'w').write('{%s}' % j); open(apps + '/' + n + '/booted', 'w').write('1')
open(out + '/rest_mode_test.c', 'w').write(c)
subprocess.run(['clang', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-o', out + '/rest_mode_test', out + '/rest_mode_test.c'], check=True)
subprocess.run([out + '/rest_mode_test'], check=True)
