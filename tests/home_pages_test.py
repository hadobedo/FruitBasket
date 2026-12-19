"""Home screen pages: the pure page logic (sdk/runtime/home_pages.h), compiled with a C harness, and the framework's
paged home screen program (names, hashes, binding counts) checked against what phoned and g.asm expect.

Usage: python tests/home_pages_test.py [--cc clang]
No game files, PS5 calls or game addresses are used.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument('--cc', default='clang')
args = p.parse_args()
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'sdk/layout'))
from phonekit import framework as fw, ui
from phonekit.game import joaat
from phonekit.rbftree import parse

harness = r'''
#include <assert.h>
#include <stdio.h>
#include "home_pages.h"
int main(void) {
    // the focus value after a page change: page 1 icon i is i, page 2 tile i is 64 + i (clamped); never the rest value
    assert(hp_focus_value(1, 0) == 0 && hp_focus_value(1, 17) == 17 && hp_focus_value(1, 99) == 63 && hp_focus_value(1, -1) == 0);
    assert(hp_focus_value(2, 0) == 64 && hp_focus_value(2, 4) == 68 && hp_focus_value(2, 20) == 79);
    // D-pad past the ends: Right on the last icon, Left on the first; one icon is both; elsewhere the game's own move
    assert(hp_pos(0, 5) == HP_POS_FIRST && hp_pos(4, 5) == HP_POS_LAST && hp_pos(0, 1) == (HP_POS_FIRST | HP_POS_LAST));
    assert(hp_pos(2, 5) == 0 && hp_pos(5, 5) == 0 && hp_pos(-1, 5) == 0 && hp_pos(0, 0) == 0);
    assert(hp_wrap(HP_POS_LAST, 1, 0) == 1 && hp_wrap(HP_POS_FIRST, 0, 1) == -1 && hp_wrap(HP_POS_LAST, 0, 1) == 0);
    assert(hp_wrap(HP_POS_FIRST, 1, 0) == 0 && hp_wrap(0, 1, 0) == 0 && hp_wrap(HP_POS_FIRST | HP_POS_LAST, 1, 1) == 0);
    // no split until the game's count is known, nothing of ours, or all fit
    assert(hp_keep(5, 0, 20) == 5 && hp_keep(0, 14, 20) == 0 && hp_keep(6, 14, 20) == 6);
    assert(hp_keep(8, 14, 20) == 6);            // 22 icons: 2 of ours go to page 2
    assert(hp_keep(8, 11, 20) == 8);            // 19: all on page 1
    assert(hp_keep(8, 12, 12) == 0);            // page 1 full of the game's: all 8 of ours on page 2
    assert(hp_keep(8, 30, 20) == 0);            // more game apps than page 1 holds: never negative
    assert(hp_keep(12, 14, 14) == 0 && hp_keep(20, 14, 14) == 4);           // page 2 holds HP_SLOTS at most: the rest stay on page 1
    assert(hp_keep(3, 14, 0) == 3);
    assert(hp_page_value(0, 2) == 0 && hp_page_value(1, 1) == 1 && hp_page_value(1, 2) == 2 && hp_page_value(1, 7) == 1);
    assert(hp_flip(1) == 2 && hp_flip(2) == 1 && hp_flip(0) == 2);
    int icon[HP_SLOTS] = {3, 0, -1, 16, 0, 0, 0, 1}; uint32_t v[HP_NVAL];
    hp_values(v, 2, HP_FOCUS_NONE, icon);
    assert(v[0] == 2 && v[1] == 127 && v[2] == 3 && v[3] == 0 && v[4] == 0 && v[5] == 16 && v[9] == 1);
    const uint32_t h[HP_SLOTS] = {11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26};
    uint32_t f[4] = {0, 0x984750e7u, 14, 0};
    assert(hp_focus_slot(f, 0x984750e7u, h) == 3);
    f[2] = 26; assert(hp_focus_slot(f, 0x984750e7u, h) == 15);
    f[2] = 99; assert(hp_focus_slot(f, 0x984750e7u, h) == -1);
    f[1] = 1; f[2] = 11; assert(hp_focus_slot(f, 0x984750e7u, h) == -1);
    uint32_t L1 = 0xd4e9057du, R1 = 0x29eb385cu, T = 0xc36887e5u;
    uint32_t e[4] = {0, R1, T, 0};
    assert(hp_tab(e, T, L1, R1) == 1);       // ours by its hash, wherever we think we are
    e[1] = L1; assert(hp_tab(e, T, L1, R1) == -1);
    e[2] = 5; assert(hp_tab(e, T, L1, R1) == 0);   // no hash: the game's own copy of the press, ignored
    e[3] = T; assert(hp_tab(e, T, L1, R1) == -1);
    e[1] = 7; assert(hp_tab(e, T, L1, R1) == 0);
    assert(hp_cap(NULL, HP_CAP) == HP_CAP && hp_cap("", HP_CAP) == HP_CAP && hp_cap("\n", HP_CAP) == HP_CAP && hp_cap("12\n", HP_CAP) == 12);
    assert(hp_cap(" 8", HP_CAP) == 8 && hp_cap(NULL, HP_CAP_NOCARD) == HP_CAP_NOCARD && hp_cap("x", HP_CAP_NOCARD) == HP_CAP_NOCARD && hp_cap("3", HP_CAP) == HP_CAP && hp_cap("99", HP_CAP) == HP_CAP && hp_cap("x", HP_CAP) == HP_CAP && hp_cap("4", HP_CAP) == 4 && hp_cap("32", HP_CAP) == 32);
    puts("ok");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    src, exe = os.path.join(d, 'hp.c'), os.path.join(d, 'hp')
    open(src, 'w').write(harness)
    subprocess.check_call([args.cc, '-std=c11', '-Wall', '-Werror', '-I', str(root / 'sdk/runtime'), src, '-o', exe])
    assert subprocess.check_output([exe]).strip() == b'ok'

# Replay L1 after leaving a page-two app. The game can move the ring without
# sending another focus event. A pending focus from that app must not win later.
host = (root / 'sdk/runtime/host.c').read_text()
def function(name):
    start = host.index('static void ' + name + '(')
    return host[start:host.index('\n}', start) + 2]
replay = r'''
#include <assert.h>
#include "home_pages.h"
#define L(...) ((void)0)
#define PG_FOCUS_WAIT 0.05
static int g_pgpage = 2, g_pglayout = 1, g_pgland, g_pgfst, g_pgfocus, g_held = 1;
static double g_pgft;
static int g_focus = 1;
static int count = 2;
static inline double phone_now(void) { return 0; }
static inline void pg_pos_set(int pos) {}
static inline int pg_count(void) { return 2; }
static int pg_ntiles(void) { return 5; }
static int pg_list(uint32_t *ids, int max) { return count; }
static void set_int(int i, int v) { assert(i == 3 && v == 0); }
''' + function('pages_go') + r'''
int main(void) {
    pages_go(-1, 0, "L1");
    assert(g_pgpage == 1 && g_pgfocus == 1 && !g_focus && !g_held);
    g_pgpage = 2;
    pages_go(1, -1, "wrap");
    assert(g_pgfocus == 0);
    g_pgpage = 2; count = -1;
    pages_go(-1, 0, "L1");
    assert(g_pgfocus == HP_FOCUS_NONE);
    pages_go(1, 0, "R1");
    assert(g_pgpage == 2 && g_pgfocus == HP_FOCUS_P2 + 1);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / 'replay'
    subprocess.run([args.cc, '-std=c11', '-I', str(root / 'sdk/runtime'), '-xc', '-', '-o', exe], input=replay, text=True, check=True)
    subprocess.check_call([exe], cwd=d)

# the C header and the framework agree
h = (root / 'sdk/runtime/home_pages.h').read_text()
def define(name): return int(re.search(r'#define %s (\d+)' % name, h).group(1))
assert define('HP_SLOTS') == fw.PG_SLOTS == len(fw.PG_FOCUS_EV) == 2 * len(fw.PG_TILE_MODELS)
assert define('HP_NVAL') == 2 * (1 + len(fw.PG_TILE_MODELS)) and define('HP_FOCUS_NONE') == fw.PG_FOCUS_NONE
host = (root / 'sdk/runtime/host.c').read_text()
assert '#define PG_NOBJ %d' % (1 + len(fw.PG_TILE_MODELS)) in host
# phoned's control-block cells for the page values are g.asm's
g = (root / 'sdk/runtime/g.asm').read_text()
for name in ('PGREQ', 'PGDONE', 'PGTY', 'PGENT', 'PGVAL', 'GGAME'):
    a = int(re.search(r'^%s\s+equ CTL\+(0x[0-9a-f]+)' % name, g, re.M).group(1), 16)
    c = int(re.search(r'#define %s\s+\(CTL \+ (0x[0-9a-f]+)\)' % name, host).group(1), 16)
    assert a == c, name
assert int(re.search(r'^PG_NVAL equ (\d+)', g, re.M).group(1)) == define('HP_NVAL')
# PGENT (9 x 8) and PGVAL (18 x 4) are past AP_CTL's list (0x1ba0), before the mapping's end (CTL + 0x2000)
assert 0x1ba0 <= 0x1c00 and 0x1c00 + 8 * (1 + len(fw.PG_TILE_MODELS)) <= 0x1c80 and 0x1c80 + 4 * define('HP_NVAL') <= 0x2000
r = (root / 'sdk/runtime/r.asm').read_text()
assert re.search(r'^PGENT equ CTL\+0x1c00\b', r, re.M) and re.search(r'^NPG\s+equ %d\b' % (1 + len(fw.PG_TILE_MODELS)), r, re.M)

# the generated header (what phoned is built with) carries the program and the hashes the layout posts
with tempfile.TemporaryDirectory() as d:
    import contextlib, io
    with contextlib.redirect_stdout(io.StringIO()): fw.build(d)
    files = open(os.path.join(d, 'files.h')).read()
assert 'PROG_home_pages[]' in files
for e in fw.PG_FOCUS_EV: assert '0x%08xu' % joaat(e.lower()) in files
assert '#define PG_TAB_HASH 0x%08xu' % joaat(fw.PG_TAB.lower()) in files
assert 'PG_NAMES[9] = {"PhoneHome",%s}' % ','.join('"PhoneTiles%d"' % k for k in range(8)) in files

# the program's own fragments: names and bindings (the whole file is checked by make check with the game's files)
prog = fw.home(pages=True)
assert len(prog.bytes()) < 200000   # (+ the game's 28 KB: under EDIT_CAP, or the home screen isn't edited at all)
plain = fw.home()
assert len(prog.frags) > len(plain.frags)
paths, names = [], []
def walk(n):
    if n[0] != 'S': return
    for c in n[3]:
        if c[0] == 'S' and c[1] == 'Path' and any(k[0] == 'B' for k in c[3]): paths.append([k for k in c[3] if k[0] == 'B'][0][1].rstrip(b'\0').decode())
        if c[0] == 'S' and c[1] == 'Name' and any(k[0] == 'B' for k in c[3]): names.append([k for k in c[3] if k[0] == 'B'][0][1].rstrip(b'\0').decode())
        walk(c)
for f in prog.frags:
    for n in parse(f)[1]: walk(n)
for i in range(fw.PG_SLOTS):
    assert 'PAN_PgTile%d' % i in names
    # A hidden page-2 tile took Cross on page 1 after L1. Only the home screen
    # should handle Accept. Tiles report focus without opening a scene.
    tile = fw._pg_tile(i)
    assert not any(fw.kids(b, 'FlowOp') or fw.kids(b, 'ScriptEventOp')
                   for b in fw.kids(fw.behaviors(tile), 'Item')), i
    # each tile's icon value: its images, disc and tile (the game takes 32 bindings per value)
    assert paths.count(fw.PG_ICON(i)) <= 32
assert len(set(n for n in names if n.startswith('PAN_PgTile'))) == fw.PG_SLOTS   # focusables need distinct names
assert paths.count(fw.PG_PAGE()) <= 32 and paths.count(fw.PG_FOCUS()) >= 2
assert not any(p.startswith('UiHomeScreenApp.') for p in paths)   # nothing of ours binds the game's model
print('home pages ok')
