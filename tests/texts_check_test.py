#!/usr/bin/env python3
"""phoned's look at its own texts (host.c texts_check): a text whose record is gone from the game is sent again after two
looks, an intact one, an empty one or one not sent yet is left alone, and nothing is looked at while a request is in.
Run from the repo root: python3 tests/texts_check_test.py (clang)"""
import os, subprocess
out = os.path.abspath('tests/build'); os.makedirs(out, exist_ok=True)
host = open('sdk/runtime/host.c').read()
sec = host[host.index('#define RAWTEXT_TY'):host.index('static void pages_sync(void) {')]
c = r"""#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#define L(...) (g_logs++, printf(__VA_ARGS__), printf("\n"))
#define HP_SLOTS 16
#define NV 14
#define NRO 33
#define VMOD(i) ((i) >> 1)
#define TOFF(i) ((i) & 1 ? 0x20 : 0x10)
#define TREQ 1
#define RREQ 2
#define RENT 0x9000
static int g_logs, g_gbusy, g_pgtpend, g_rpend, g_req, g_pgst = 6, g_rblk = 1, g_rst[NRO]; static pid_t g_pid = 5;
static uint64_t g_htype = 0x77, g_pgent[9]; static char g_pgtx[HP_SLOTS][16]; static uint8_t g_pgtxok[HP_SLOTS];
static char g_tv[NV][64]; static uint8_t g_tset[NV], g_tsent[NV]; static char g_rtv[NRO][2][64]; static uint8_t g_rtset[NRO][2], g_rtsent[NRO][2];
static uint64_t M[0x2000]; static int g_reads;
static uint64_t rq(uint64_t a) { g_reads++; return a < sizeof M ? M[a / 8] : 0; }
static uint32_t rdw(uint64_t a) { (void)a; return (uint32_t)g_req; }
static int heap(uint64_t p) { return p >= 0x100 && p < sizeof M; }
static int live(void) { return 1; }
static int mready(int m) { (void)m; return 1; }
static uint64_t ment(int k) { return 0x8000 + 8 * (uint64_t)k; }
""" + sec + r"""
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static void obj(uint64_t e, uint64_t o, uint32_t off, uint64_t x, uint64_t rec) {
    M[e / 8] = o | 1ull << 56; M[o / 8] = g_htype; M[(o + off) / 8] = x; M[x / 8] = RAWTEXT_TY; M[(x + 0x18) / 8] = rec; }
int main(void) {
    g_pgent[1] = 0x200; strcpy(g_pgtx[1], "fruitbasket_02"); g_pgtxok[1] = 1; obj(0x200, 0x300, 0x20, 0x400, 9);
    M[0x8000 / 8] = 0x500; strcpy(g_tv[0], "hi"); g_tset[0] = g_tsent[0] = 1; obj(0x500, 0x600, 0x10, 0x700, 9);
    g_tset[1] = g_tsent[1] = 1;                                  /* an empty text: no record is right */
    g_rst[2] = 4; M[(RENT + 16) / 8] = 0x800; strcpy(g_rtv[2][0], "row"); g_rtset[2][0] = 1; g_rtsent[2][0] = 2; obj(0x800, 0x900, 0x10, 0xa00, 9);
    texts_check(1); texts_check(2); CHECK(g_pgtxok[1] && g_tsent[0] && g_rtsent[2][0] == 2 && !g_logs);
    M[0x418 / 8] = 0; texts_check(3); CHECK(g_pgtxok[1]);        /* once may be a text on its way */
    M[0x418 / 8] = 9; texts_check(4); M[0x418 / 8] = 0; texts_check(5); CHECK(g_pgtxok[1] && !g_logs);
    M[0x718 / 8] = 0; M[0xa00 / 8] = 0x1234; g_req = 1; g_reads = 0; texts_check(6); CHECK(g_pgtxok[1] && !g_reads);   /* a request is in */
    g_req = 0; texts_check(6.2); CHECK(!g_pgtxok[1] && g_tsent[0] && g_logs == 1);
    texts_check(6.4); CHECK(g_tsent[0]);                         /* twice a second at most */
    texts_check(7); CHECK(!g_tsent[0] && !g_rtsent[2][0] && g_tsent[1]);
    g_reads = 0; g_tset[1] = 0; g_rst[2] = 0; texts_check(8); texts_check(9); CHECK(!g_reads);   /* being sent again: not looked at */
    g_rst[2] = 4; g_rtsent[2][0] = 2; M[0x900 / 8] = 0; texts_check(10); texts_check(11); CHECK(g_rtsent[2][0] == 2);   /* the object itself gone */
    M[0x900 / 8] = g_htype; for (int i = 0; i < 12; i++) { g_rst[i] = 4; g_rtset[i][1] = 1; g_rtsent[i][1] = 2; strcpy(g_rtv[i][1], "x"); }
    g_reads = 0; texts_check(12); CHECK(g_reads && g_reads <= 4 * 6);   /* a few a pass ... */
    for (int i = 0; i < 9; i++) texts_check(12.01 + i / 100.0);
    g_reads = 0; texts_check(12.2); CHECK(!g_reads);             /* ... and a round at most twice a second */
    printf("texts check: ok\n"); return 0;
}
"""
open(out + '/texts_check_test.c', 'w').write(c)
subprocess.run(['clang', '-O1', '-Wall', '-Werror', '-fsanitize=address,undefined', '-o', out + '/texts_check_test', out + '/texts_check_test.c'], check=True)
subprocess.run([out + '/texts_check_test'], check=True)
