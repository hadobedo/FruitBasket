"""A phoned that takes over with the phone closed, in a game whose home screen has pages: phoned's model adoption
(sdk/runtime/host.c model_tick), the page models' check and pages_tick, and the first list (grid_tick), compiled
against a made-up game memory and a fake notify cave.

The regression (0.3.0, live): the models were adopted at once, but the page models were only checked once the walker
had seen a hint-widget text (the class), which came ~23 s later. The first phone open waited its 3 s for page 2, put
all 7 apps on page 1 (5 rows), and the extra icons stayed until the phone was closed and opened again. The class is
now the adopted model's own: the page models are checked at the takeover.

Also checked: page models that are gone (the single page, at once), the live log's late check (the split is
published as soon as it comes), and a stale ATYPE (nothing adopted, no class learnt).

Usage: python tests/takeover_pages_test.py [--cc clang]
No game files, PS5 calls or game addresses are used.
"""
import argparse
import os
import re
import subprocess
import tempfile
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument('--cc', default='clang')
args = p.parse_args()
root = Path(__file__).resolve().parents[1]
host = (root / 'sdk/runtime/host.c').read_text(encoding='utf-8')
fbutil = (root / 'sdk/runtime/fbutil.h').read_text(encoding='utf-8')


def cut(start, end):
    a = host.index(start)
    return host[a:host.index(end, a)]


ctl = '\n'.join(m.group(0) for m in re.finditer(r'^#define \w+ +\(CTL \+ 0x[0-9a-f]+\)', host, re.M))
models = cut('static uint64_t g_htype;', 'static const char *const MNAME')
live = cut('static int live(void)', 'static int mready(')
pgdecl = cut('#define PG_ON ', 'static void pages_focus_seen(')
pgfile = cut('static void pages_save(void)', 'static int pages_want(')
pgfn = cut('static int pages_take(const int *ord, int no) {', 'static char g_pgtx[')
pgtick = cut('static void pages_tick(double t)', '// ---- capacity')
texts = cut('static char g_pgtx[', '// Are our texts still in the game?')
fb = fbutil[fbutil.index('static char *fb_slurp('):fbutil.index('// the console')] + \
    fbutil[fbutil.index('static int fb_put('):fbutil.index('// A payload already running')]
fo_decls = cut('#include "first_open.h"', 'static void grid_learn(')
grid = cut('static int grid_before(', '// ---- list rows')

harness = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <stdlib.h>
#include <time.h>
#include "home_pages.h"
#include "capacity.h"
#define NAPPS CAP_TABLE
#define GAME_MAX 32
#define ICON_BASE 0x1400u
#define HOST_ID 0x50484f4eu
#define MODEL0 "PhoneApp"
#define NMODEL 7
#define HEAP_LO 0xf000000000ull
#define HEAP_HI 0xf100000000ull
#define CTL 0x8073e000ull
static int heap(uint64_t p) { return p >= HEAP_LO && p < HEAP_HI; }
''' + fb + ctl + r'''
static const char *const PG_NAMES[9] = {"PhoneHome", "PhoneTiles0", "PhoneTiles1", "PhoneTiles2", "PhoneTiles3", "PhoneTiles4", "PhoneTiles5", "PhoneTiles6", "PhoneTiles7"};
#define NB 65536
static struct { uint64_t a; uint8_t v, used; } M[NB];
static unsigned slot_of(uint64_t a) { unsigned h = (unsigned)((a * 0x9e3779b97f4a7c15ull) >> 48) % NB;
    while (M[h].used && M[h].a != a) h = (h + 1) % NB; return h; }
static void mem_clear(void) { memset(M, 0, sizeof M); }
static int dr(uint64_t a, void *out, size_t n) { for (size_t i = 0; i < n; i++) { unsigned h = slot_of(a + i); ((uint8_t *)out)[i] = M[h].used ? M[h].v : 0; } return 0; }
static int dw(uint64_t a, const void *in, size_t n) { for (size_t i = 0; i < n; i++) { unsigned h = slot_of(a + i); M[h].a = a + i; M[h].used = 1; M[h].v = ((const uint8_t *)in)[i]; } return 0; }
static uint64_t rq(uint64_t a) { uint64_t v; dr(a, &v, 8); return v; }
static uint32_t rdw(uint64_t a) { uint32_t v; dr(a, &v, 4); return v; }
static int w32(uint64_t a, uint32_t v) { return dw(a, &v, 4); }
static int w64(uint64_t a, uint64_t v) { return dw(a, &v, 8); }
static uint32_t joaat_cs(const char *s) { uint32_t h = 0; for (; *s; s++) { h += (uint8_t)*s; h += h << 10; h ^= h >> 6; } h += h << 3; h ^= h >> 11; h += h << 15; return h; }
static double g_now; static double phone_now(void) { return g_now; }
static char logs[256][160]; static int nlog;
static void L(const char *f, ...) { va_list ap; va_start(ap, f); char b[160]; vsnprintf(b, sizeof b, f, ap); va_end(ap);
    puts(b); if (nlog < 256) strcpy(logs[nlog++], b); }
static int logged(const char *s) { for (int i = 0; i < nlog; i++) if (strstr(logs[i], s)) return 1; return 0; }
// ---- phoned's state the code uses ----
struct app { int used, ready, hidden, glyph; uint32_t id; char slug[24], name[32]; };
static struct app A[NAPPS];
static int g_nt = 1, g_gdirty = 1, g_card = 0, g_capdirty, g_inapp, g_gofull, g_ngo, g_gretry; static double g_gfail;
static uint64_t g_gobj, g_goff, g_gity, g_gbty;
struct gobj { uint32_t id; uint64_t item_e, box_e; };
static struct gobj GO[CAP_GOBJ];
static int g_sync; static void sync_reset(void) { g_sync++; }
static uint64_t ment(int k) { return AENT2 + 0x100 + k * 8; }
static uint64_t handle_entry(uint64_t slot) { uint32_t h = rdw(slot); return h ? 0xf0e0000000ull + (h >> 4) * 8 : 0; }
''' + models + r'''
static int g_ust[NMODEL];
''' + live + pgdecl + fo_decls + r'''
static void pages_pad(double t) { (void)t; }
static void pages_texts(double t);
static void pages_sync(void) {}
static int ot_icon_coming(int k) { (void)k; return 0; }
#define NRO 33
#define H_PP 4
#define RREQ (CTL + 0x1100)
#define RMISS (CTL + 0x1108)
#define RDST (CTL + 0x1110)
#define RTXT (CTL + 0x1300)
static unsigned g_hmask = 1u << H_PP; static int g_rpend, g_pgtpend, g_rblk = 1; static int rows_block(void) { return g_rblk; }
static struct { char name[16]; } ICONS[CAP_ICONS];
static int pages_take(const int *ord, int no);
''' + grid + pgfile + pgfn + pgtick + texts + r'''
// ---- the game: the model class, objects of it, and the notify cave serving grid allocations ----
#define CLS 0x80000007000ull
static uint64_t obj(int i, uint64_t cls) {   // a live object of `cls` and its handle-table entry
    uint64_t o = 0xf000700000ull + (uint64_t)i * 0x100, e = 0xf000800000ull + (uint64_t)i * 8;
    w64(o, cls); w64(e, (1ull << 56) | o); return e; }
static uint32_t handles;
static double g_dead; static uint64_t dead_e, dead_v; static double dead_t;   // the next page model's entry reads 0 for g_dead s
static void cave(void) {
    if (dead_e && g_now - dead_t >= g_dead) { w64(dead_e, dead_v); dead_e = 0; g_dead = 0; }
    if (rdw(AREQ) != 1) return;
    uint32_t sel = rdw(ASEL); assert(sel == 2 || sel == 3);
    uint64_t e = 0xf0e0000000ull + (uint64_t)(handles + 1) * 8;
    w64(e, (1ull << 56) | (0xf000900000ull + handles * 0x100)); w64(0xf000900000ull + handles * 0x100, rq(ATYPE));
    if (g_dead && !dead_e && rdw(ANAME) == joaat_cs(PG_NAMES[0])) { dead_e = e; dead_v = rq(e); dead_t = g_now; w64(e, 0); }
    w32(HSLOT3 + (sel == 3 ? 8 : 0), (++handles) << 4); w32(AREQ, 3);
}
static int misses, writes;
static void rcave(void) {   // r.asm: an object that isn't of ATYPE's class is skipped and counted
    if (rdw(RREQ) != 1) return;
    if (rq(ATYPE) != CLS) { misses++; w32(RMISS, rdw(RMISS) + 1); } else writes++;
    w32(RREQ, 0);
}
static int publishes, last_n;
static double g_open; static int g_noclass;   // (g_noclass: the adopted model's class unused, as before the fix)   // the phone opens: the game's list is there (grid_learn's types and count)
static int ticks;
static void step(double t) {
    g_now = t; cave();
    if (t >= g_open && !g_gity) { g_gity = 0x80000001000ull; g_gbty = 0x80000002000ull; g_glgame = 14; g_open_t = t; }
    int nl = nlog;
    model_tick(t); if (g_noclass) g_htype = 0;
    if (g_mstate == 4 && g_mreg) for (int k = 1; k < NMODEL; k++) g_ust[k] = 4;   // (ui_tick adopts the others)
    grid_tick(t);
    pages_tick(t); if ((++ticks & 3) == 0) rcave();
    for (int i = nl; i < nlog; i++) { int n; if (sscanf(logs[i], "grid: %d app", &n) == 1) { publishes++; last_n = n; } }
}
// a takeover: the earlier phoned's models and page models (pages.state) are in the game; ATYPE still the class
static void takeover(int napps, int pages_gone, int appid) {
    mem_clear(); memset(A, 0, sizeof A); memset(GO, 0, sizeof GO); memset(g_ust, 0, sizeof g_ust);
    nlog = 0; handles = 0; publishes = last_n = 0; g_ngo = 0; g_gdirty = 1; g_gstate = 0; g_gpend = 0; g_gbusy = 0;
    g_htype = 0; g_mstate = 0; g_mreg = 0; g_gity = g_gbty = 0; g_glgame = g_gheld = g_gshown = 0; g_open_t = 0;
    memset(&g_ghold, 0, sizeof g_ghold);
    g_pglayout = g_pgloaded = g_pgcheck = g_pgst = 0; g_pgrun = 0; g_pggame = 0; g_pgn2 = g_pgn3 = 0; g_pgpage = 1;
    memset(g_pgent, 0, sizeof g_pgent);
    w32(SESSION, 0x5e55); w32(AREQ, 9); w64(ATYPE, CLS); w32(APPID, appid ? HOST_ID : 0);
    w64(AENT, obj(0, CLS));
    char b[200]; int n = snprintf(b, sizeof b, "%08x 1", 0x5e55);
    for (int i = 0; i < 5; i++) n += snprintf(b + n, sizeof b - n, " %lx", (unsigned long)obj(1 + i, pages_gone && i == 2 ? CLS + 0x1000 : CLS));
    b[n++] = '\n'; assert(!fb_put(PG_STATE, b, (size_t)n));
    for (int k = 0; k < napps; k++) { A[k].used = A[k].ready = 1; A[k].id = 0x1000 + 0x40 * (k + 1) + k;
        snprintf(A[k].slug, sizeof A[k].slug, "app%d", k); snprintf(A[k].name, sizeof A[k].name, "App %02d", k); }
}
int main(void) {
    double t; setvbuf(stdout, NULL, _IONBF, 0);
    // 1. the regression: phone closed at the takeover, no hint text ever seen. The page models are checked at once,
    //    and the first open (7 apps, 14 of the game's) shows 2 on page 1 and 5 on page 2, without waiting it out
    takeover(7, 0, 1); g_open = 108;
    for (t = 100; t < 108; t += 0.01) step(t);
    assert(g_htype == CLS && logged("(the adopted model's)"));
    assert(logged("pages: this game's home screen has 2 pages (pages.state)") && logged("pages: adopted the page models") && g_pgst == 6);
    assert(publishes == 0 && g_pgrun);
    for (; t < 115; t += 0.01) step(t);
    assert(publishes == 1 && last_n == 2 && g_pgn2 == 5 && !logged("stopped waiting"));

    // 2. the page models are gone (another phoned's game): the single page at once, all 7 on page 1, no wait
    takeover(7, 1, 1); g_open = 208;
    for (t = 200; t < 215; t += 0.01) step(t);
    assert(logged("from before is gone: no pages this game") && g_pgst == 9);
    assert(publishes == 1 && last_n == 7 && g_pgn2 == 0 && !logged("waits for"));

    // 3. the live log's order (the class learnt only from a hint text, 14 s after the phone opened): the 3 s wait,
    //    all 7 on page 1, then the split as soon as the page models are checked
    takeover(7, 0, 1); g_open = 301;
    g_noclass = 1;
    for (t = 300; t < 306; t += 0.01) step(t);
    assert(publishes == 2 && last_n == 7 && logged("stopped waiting after 3 s (page 2)") && !logged("adopted the page models"));
    g_noclass = 0; g_htype = CLS;   // (wk_poll: a hint text)
    for (; t < 308; t += 0.01) step(t);
    assert(logged("pages: adopted the page models") && g_pgst == 6);
    assert(publishes == 3 && last_n == 2 && g_pgn2 == 5);

    // 4. a stale ATYPE (an earlier phoned stopped mid grid allocation): not our model, not adopted, no class learnt
    takeover(1, 0, 1); w64(ATYPE, 0x80000001000ull);
    for (t = 400; t < 402; t += 0.01) { g_now = t; model_tick(t); }
    assert(!g_htype && g_mstate != 4 && !logged("model: adopted"));

    // 5. a new game with 16 tiles: all nine page models are made before page 2 counts as ready, then 12 apps split 2 + 10
    takeover(12, 0, 1); remove(PG_STATE); g_open = 500;
    g_pgloaded = 1; g_pglayout = 4;   // (pages_served)
    for (t = 500; t < 510; t += 0.01) { step(t); if (g_pgst == 6) for (int i = 0; i < PG_NOBJ; i++) assert(g_pgent[i]); }
    assert(g_pgst == 6 && logged("PhoneTiles7 registered") && g_pgn2 == 10 && last_n == 2);
    for (int i = 0; i < 10; i++) assert(g_pgslot[i] >= 0);
    // ... and the next phoned in the same game adopts all nine
    memset(g_pgent, 0, sizeof g_pgent); g_pglayout = g_pgloaded = g_pgcheck = g_pgst = 0; nlog = 0;
    for (; t < 512; t += 0.01) step(t);
    assert(g_pglayout == 4 && g_pgst == 6 && logged("pages: adopted the page models") && !logged("registered") && g_pgent[8] && g_pgn2 == 10);

    // 6. the object just made looks dead for 0.3 s (the game's collector is moving it): looked at again, page 2 as usual
    takeover(16, 0, 1); remove(PG_STATE); g_open = 600; g_pgloaded = 1; g_pglayout = 4; g_dead = 0.3;
    for (t = 600; t < 610; t += 0.01) step(t);
    assert(g_pgst == 6 && logged("PhoneHome looked dead") && !logged("no pages this game") && g_pgn2 == 14 && last_n == 2);
    // ... and one that stays dead: given up after LOOK_S, once
    takeover(7, 0, 1); remove(PG_STATE); g_open = 700; g_pgloaded = 1; g_pglayout = 4; g_dead = 1000;
    for (t = 700; t < 701.9; t += 0.01) step(t);
    assert(!logged("no pages this game"));
    for (; t < 710; t += 0.01) step(t);
    assert(g_pgst == 9 && logged("PhoneHome allocation failed (AREQ 3): no pages this game") && last_n == 7);

    // 7. 17 apps with painted icons, a new game: the page 2 names go in right after the first list, none missed
    for (int k = 0; k < CAP_ICONS; k++) snprintf(ICONS[k].name, sizeof ICONS[k].name, "fruitbasket_%02d", k + 1);
    takeover(17, 0, 1); remove(PG_STATE); g_open = 800; g_pgloaded = 1; g_pglayout = 4; g_dead = 0; misses = writes = 0;
    for (int k = 0; k < 17; k++) A[k].id = ICON_BASE + k;
    double list = 0, named = 0;
    for (t = 800; t < 810; t += 0.01) { step(t); if (publishes && !list) list = t;
        if (list && !named) { int n = 0; for (int i = 0; i < 15; i++) n += pg_painted(i, g_pgslot[i]); if (n == 15) { named = t; assert(g_ngo == 2); } } }
    assert(g_pgn2 == 15 && list && named && named - list < 0.3 && !misses && g_ngo == 17 && publishes == 1);
    puts("takeover pages ok");
    return 0;
}
'''

with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as d:
    c, exe = os.path.join(d, 'takeover.c'), os.path.join(d, 'takeover')
    open(c, 'w').write(harness)
    subprocess.check_call([args.cc, '-std=gnu11', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-Wno-unused-variable',
                           '-Wno-unused-but-set-variable', f'-DPDIR="{d}"', '-I', str(root / 'sdk/runtime'), c, '-o', exe])
    r = subprocess.run([exe], capture_output=True, text=True); out = r.stdout
    assert r.returncode == 0, out + r.stderr
    assert out.strip().endswith('takeover pages ok'), out
print('takeover pages ok')
