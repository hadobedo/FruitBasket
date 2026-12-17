"""An app updated in place keeps its painted home icon tile.

Compiles the production stage_swap() and swap_tile() from sdk/runtime/host.c against a small mock of the app table and
the home icon lookup, then replays the live log from a Digamma update (00:27:10): the old run showed tile 1401
(ICON_BASE + 1), the new registration came in with its glyph's id 1081. Before the fix the swap took 1081, the grid made
objects for it and listed the glyph, then owntex.c put 1401 back a moment later.

Usage: python tests/home_icon_update_test.py --cc clang
No PS5 calls, game addresses, or generated payloads are used.
"""
import argparse
import os
from pathlib import Path
import subprocess

p = argparse.ArgumentParser()
p.add_argument('--cc', default='clang')
args = p.parse_args()
root = Path(__file__).resolve().parents[1]
source = (root / 'sdk/runtime/host.c').read_text(encoding='utf-8')
start = source.index('static uint32_t swap_tile(')
end = source.index('static void app_drop(', start)
functions = source[start:end]
harness = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "capacity.h"
#define ICON_BASE 0x1400u
#define NAPPS 16
struct app {
    int used, ready; char slug[24]; uint32_t id, fallback; uint8_t *screen, *own, *got;
    int npics; struct pic { uint64_t key; uint8_t *orig; } pic[4];
};
static struct app A[NAPPS], g_stage[NAPPS];
static int g_active = -1, g_tab3 = -2, g_vpage, g_appsdirty, g_gdirty, released, cards;
static int icon_in;   // owntex.c: the app's painted icon is in the game (ready, not closing or failed)
static char icon_slug[24];
static int ot_icon(const char *slug, uint64_t *key, uint32_t *member) {
    *key = 1; *member = 2; return icon_in && !strcmp(slug, icon_slug);
}
static void pics_release(struct app *a) { (void)a; released++; }
static void set_active(int k) { g_active = k; }
static void screen_switch(int k) { (void)k; }
static void vpage_force(void) {}
static void card_update(void) { cards++; }
#define L(...) (printf(__VA_ARGS__), putchar('\n'))
'''
harness += functions
harness += r'''
static void put(struct app *a, const char *slug, uint32_t id, uint32_t fallback) {
    memset(a, 0, sizeof *a); a->used = a->ready = 1; strcpy(a->slug, slug); a->id = id; a->fallback = fallback;
    a->screen = malloc(8); a->own = NULL; a->got = malloc(8);
}
static void drop(int k) { free(A[k].screen); free(A[k].got); memset(&A[k], 0, sizeof A[k]); }
int main(void) {
    // The live case: Digamma (slot 1, glyph 2) shows its painted icon, then updates in place
    put(&A[1], "digamma", ICON_BASE + 1, 0x1081);
    put(&g_stage[1], "digamma", 0x1081, 0x1081);
    strcpy(icon_slug, "digamma"); icon_in = 1;
    stage_swap(1);
    assert(A[1].id == ICON_BASE + 1 && A[1].fallback == 0x1081 && !g_stage[1].used && released == 1);
    assert(g_gdirty && g_appsdirty && cards == 1);   // (the grid still relists: a new name can move it)
    drop(1);

    // The icon isn't in the game (never was, closing, failed): the glyph's id, as before
    put(&A[1], "digamma", 0x1081, 0x1081);
    put(&g_stage[1], "digamma", 0x1081, 0x1081);
    stage_swap(1); assert(A[1].id == 0x1081); drop(1);
    put(&A[1], "digamma", ICON_BASE + 1, 0x1081);
    put(&g_stage[1], "digamma", 0x1081, 0x1081);
    icon_in = 0; stage_swap(1); assert(A[1].id == 0x1081); drop(1);

    // The new build has no painted icon (no fallback): its own id
    icon_in = 1;
    put(&A[1], "digamma", ICON_BASE + 1, 0x1081);
    put(&g_stage[1], "digamma", 0x1081, 0);
    stage_swap(1); assert(A[1].id == 0x1081); drop(1);

    // A new glyph: the icon tile is kept, the new glyph is the fallback for later
    put(&A[1], "digamma", ICON_BASE + 1, 0x1081);
    put(&g_stage[1], "digamma", 0x10c1, 0x10c1);
    stage_swap(1); assert(A[1].id == ICON_BASE + 1 && A[1].fallback == 0x10c1); drop(1);

    // Another app's icon being in says nothing about this one
    strcpy(icon_slug, "pedswap");
    put(&A[1], "digamma", ICON_BASE + 1, 0x1081);
    put(&g_stage[1], "digamma", 0x1081, 0x1081);
    stage_swap(1); assert(A[1].id == 0x1081); drop(1);

    // Slots past the painted ones never take an icon id (none now: every slot is painted)
#if CAP_ICONS < NAPPS
    strcpy(icon_slug, "late");
    put(&A[CAP_ICONS], "late", ICON_BASE + CAP_ICONS, 0x1000 + CAP_ICONS);
    put(&g_stage[CAP_ICONS], "late", 0x1000 + CAP_ICONS, 0x1000 + CAP_ICONS);
    stage_swap(CAP_ICONS); assert(A[CAP_ICONS].id == 0x1000 + CAP_ICONS); drop(CAP_ICONS);
#endif

    // An app on screen stays active through the swap
    strcpy(icon_slug, "digamma"); g_active = 1;
    put(&A[1], "digamma", ICON_BASE + 1, 0x1081);
    put(&g_stage[1], "digamma", 0x1081, 0x1081);
    stage_swap(1); assert(A[1].id == ICON_BASE + 1 && g_active == 1); drop(1);
    puts("home icon update keeps its tile"); return 0;
}
'''
out = root / 'tests/build'
out.mkdir(parents=True, exist_ok=True)
c = out / 'home_icon_update_host.c'
c.write_text(harness, encoding='utf-8')
exe = out / ('home_icon_update_host.exe' if os.name == 'nt' else 'home_icon_update_host')
subprocess.run([args.cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                '-I', str(root / 'sdk/runtime'), str(c), *(['-static'] if os.name == 'nt' else []), '-o', str(exe)], check=True)
subprocess.run([str(exe)], check=True)
