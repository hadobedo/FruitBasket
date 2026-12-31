"""More than 8 apps: the pure capacity rules (sdk/runtime/capacity.h), the three-page navigation (home_pages.h), the
three-page home screen program (framework.py), and the host's use of them (host.c, owntex.c), checked without a game.

Usage: python tests/capacity_test.py [--cc clang]
No game files, PS5 calls or game addresses are used. Temporary files go to $TMPDIR.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument('--cc', default=os.environ.get('CC', 'clang'))
args = p.parse_args()
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'sdk/layout'))
from phonekit import framework as fw
from phonekit.rbftree import parse

harness = r'''
#include <assert.h>
#include <stdio.h>
#include "capacity.h"
#include "home_pages.h"

static struct cap_limit lim(int wide, int on, int failed, int layout, unsigned audio) {
    struct cap_in in = {wide, on, failed, layout, audio, audio == 5 ? CAP_TABLE : audio == 4 ? CAP_LEGACY : 0, 14, HP_CAP}; return cap_limit(&in);   // (14 game apps)
}
static struct cap_limit lim_game(int game, int cap) {
    struct cap_in in = {1, 1, 0, 2, 5, CAP_TABLE, game, cap}; return cap_limit(&in);
}
// a fake host table: admit apps one by one as host.c does (cap_admit, then a free slot below cap_slot_max)
static int table[CAP_TABLE];
static int used(void) { int n = 0; for (int k = 0; k < CAP_TABLE; k++) n += table[k]; return n; }
static int admit(const struct cap_limit *l, int store_in, int is_store) {
    if (cap_admit(used(), store_in, is_store, l)) return -1;
    for (int k = 0; k < cap_slot_max(l); k++) if (!table[k]) { table[k] = 1; return k; }
    return -1;
}
// hp_keep, as every host before 0.3.0 placed up to 8 apps
static void same_as_before(void) {
    for (int n = 0; n <= CAP_LEGACY; n++) for (int game = 0; game <= 34; game++) for (int cap = 0; cap <= HP_CAP_MAX; cap++) {
        struct cap_place p2 = cap_place(n, game, cap, 2), p1 = cap_place(n, game, cap, 1);
        int keep = hp_keep(n, game, cap);
        assert(p2.keep == keep && p2.n2 == n - keep && !p2.n3 && !p2.unplaced);
        assert(p1.keep == n && !p1.n2 && !p1.n3 && !p1.unplaced);   // (pages off: every one on page 1, as before)
        struct cap_place p3 = cap_place(n, game, cap, 3);   // the three-page layout places 8 or fewer just the same
        assert(p3.keep == keep && p3.n2 == n - keep && !p3.n3 && !p3.unplaced);
    }
}
// every app has one place or is counted unplaced, page 1 never gets more than its table holds, the tiles never more
// than eight each
static void reachable(void) {
    const int ns[] = {0, 1, 7, 8, 9, 15, 16, 17, 24, 25, 40};
    for (unsigned i = 0; i < sizeof ns / sizeof *ns; i++) for (int pages = 1; pages <= 3; pages++)
        for (int game = 0; game <= 34; game++) for (int cap = 0; cap <= HP_CAP_MAX; cap += 4) {
            int n = ns[i], tiles = pages >= 3 ? CAP_TILES3 : CAP_TILES; struct cap_place p = cap_place(n, game, cap, pages);
            assert(p.keep >= 0 && p.n2 >= 0 && p.n3 >= 0 && p.unplaced >= 0);
            assert(p.keep + p.n2 + p.n3 + p.unplaced == n);
            assert(p.keep <= CAP_GRID && p.n2 <= tiles && p.n3 <= tiles);
            if (pages < 2) assert(!p.n2 && !p.n3);
            if (pages < 3) assert(!p.n3);
            int most = CAP_GRID + (pages >= 2 ? tiles : 0) + (pages >= 3 ? tiles : 0);
            assert(p.unplaced == (n > most ? n - most : 0) || p.keep < CAP_GRID);   // (only past what all pages hold)
            if (pages == 3 && n <= CAP_TABLE) assert(!p.unplaced);   // with three pages every one of 16 has a place
            if (p.n3) assert(p.n2 == tiles);                      // page 3 only once page 2 is full
        }
    // no free room on page 1 (the game's own apps fill it): 16 still fit on pages 2 and 3
    struct cap_place p = cap_place(16, 20, 16, 3); assert(p.keep == 0 && p.n2 == 8 && p.n3 == 8 && !p.unplaced);
    p = cap_place(17, 20, 16, 3); assert(p.keep == 1 && p.n2 == 8 && p.n3 == 8 && !p.unplaced);   // (past its last row, as hp_keep did)
    p = cap_place(16, 20, 16, 2); assert(p.keep == 0 && p.n2 == 16 && !p.unplaced);                // two pages: page 2 holds all 16
    p = cap_place_tiles(16, 20, 16, 2, CAP_TILES3); assert(p.keep == 8 && p.n2 == 8 && !p.unplaced);   // an 8-tile host's home screen: page 1 takes 8 at most
    p = cap_place_tiles(17, 20, 16, 2, CAP_TILES3); assert(p.keep == 8 && p.n2 == 8 && p.unplaced == 1);
    p = cap_place(9, 0, 0, 1); assert(p.keep == 8 && p.unplaced == 1);                             // pages off: GTAB holds 8
    p = cap_place(16, 0, 16, 3); assert(p.keep == 8 && p.n2 == 8 && !p.n3);                        // count not known: page 1 first
    p = cap_place(16, 14, 16, 3); assert(p.keep == 2 && p.n2 == 8 && p.n3 == 6);                   // room for two on page 1
}
static void limits(void) {
    struct cap_limit l = lim(0, 1, 0, 3, 5); assert(l.limit == 8 && l.why == CAP_WHY_SETTING);   // the switch is off
    l = lim(1, 1, 0, 3, 4); assert(l.limit == 8 && l.why == CAP_WHY_AUDIO);                         // a v4 mixer
    l = lim(1, 1, 0, 2, 0); assert(l.limit == CAP_TABLE && l.why == CAP_WHY_NONE);                  // no mixer heard (yet): every app all the same
    l = lim(1, 1, 0, 0, 0); assert(l.limit == 8 && l.why == CAP_WHY_HOME);                          // ... once there is a home screen
    l = lim(1, 0, 0, 3, 5); assert(l.limit == 8 && l.why == CAP_WHY_PAGES);                         // pages off
    l = lim(1, 1, 1, 3, 5); assert(l.limit == 8 && l.why == CAP_WHY_PAGES);                         // pages failed this game
    l = lim(1, 1, 0, 0, 5); assert(l.limit == 8 && l.why == CAP_WHY_HOME);                          // no home screen yet
    l = lim(1, 1, 0, 2, 5); assert(l.limit == CAP_TABLE && l.why == CAP_WHY_NONE);                  // two pages this game 
    for (int game = 0; game <= 32; game++) for (int n = 0; n <= CAP_TABLE; n++) {                    // ... and each of up to 16 has a place on them
        struct cap_place p = cap_place(n, game, 16, 2);
        assert(!p.unplaced && !p.n3 && p.keep + p.n2 == n && p.keep <= CAP_GRID && p.n2 <= CAP_TILES);
    }
    { struct cap_place p = cap_place(10, 14, 16, 2); assert(p.keep == 2 && p.n2 == 8); }             // 14 game apps: 10 of ours fit without scrolling
    { struct cap_place p = cap_place(12, 14, 16, 2); assert(p.keep == 2 && p.n2 == 10); }            // 12: page 1 stays at 4 rows (it had a fifth)
    for (int game = 1; game <= 16; game++) for (int c = 0; c < 2; c++) {   // never a fifth row, card or not, up to the limit
        int cap = c ? HP_CAP : HP_CAP_NOCARD; struct cap_limit gl = lim_game(game, cap);
        assert(gl.limit == (game <= 14 ? CAP_TABLE : 16 + cap - game) && gl.why == (game <= 14 ? CAP_WHY_NONE : CAP_WHY_PLACE));
        for (int n = 0; n <= gl.limit; n++) { struct cap_place p = cap_place(n, game, cap, 2); assert(game + p.keep <= 16 && p.n2 <= 16); } }
    { struct cap_limit gl = lim_game(0, HP_CAP); assert(gl.limit == 16 && gl.why == CAP_WHY_PLACE); }   // count not known yet: page 2 alone
    { struct cap_place p = cap_place(18, 14, HP_CAP, 2); assert(p.keep == 2 && p.n2 == 16 && !p.unplaced); }   // the console: 14 + 2, then 16
    l = lim(1, 1, 0, 3, 5); assert(l.limit == CAP_TABLE && l.why == CAP_WHY_NONE);
    for (int w = 0; w < CAP_WHY_N; w++) assert(cap_why_word(w)[0] && !strchr(cap_why_word(w), ' '));
    assert(!strcmp(cap_why_word(99), "unknown") && !strcmp(cap_why_word(-1), "unknown"));
}
static void admission(void) {
    // 8 as before: the store takes one; 7 others with it in; the 8th app is refused (full) with the store in
    struct cap_limit l8 = lim(0, 1, 0, 3, 5), l16 = lim(1, 1, 0, 3, 5);
    memset(table, 0, sizeof table);
    assert(admit(&l8, 0, 1) == 0);
    for (int i = 1; i < 8; i++) assert(admit(&l8, 1, 0) == i);
    assert(admit(&l8, 1, 0) == -1 && cap_admit(8, 1, 0, &l8) == CAP_WHY_FULL);
    // without the store, the others leave it a slot: 7, then the store itself still gets the 8th
    memset(table, 0, sizeof table);
    for (int i = 0; i < 7; i++) assert(admit(&l8, 0, 0) == i);
    assert(admit(&l8, 0, 0) == -1);
    assert(admit(&l8, 0, 1) == 7);
    // 18 (CAP_TABLE): 0, 1, 8, 9, 16, 17 and 18 apps; with 8 every slot is below 8 (icons, v4 audio)
    assert(CAP_TABLE == 18 && l16.limit == 18 && l16.why == CAP_WHY_NONE);
    memset(table, 0, sizeof table);
    assert(admit(&l16, 0, 1) == 0);
    for (int i = 1; i < CAP_TABLE; i++) assert(admit(&l16, 1, 0) == i);
    assert(admit(&l16, 1, 0) == -1 && cap_admit(CAP_TABLE, 1, 0, &l16) == CAP_WHY_FULL && cap_admit(CAP_TABLE, 1, 1, &l16) == CAP_WHY_FULL);
    // a v5 mixer that carries 16 slots (0.3.3 and older, until this host's takes over): 16, the audio's why
    { struct cap_in in = {1, 1, 0, 2, 5, 16, 14, HP_CAP}; struct cap_limit l = cap_limit(&in);
      assert(l.limit == 16 && l.why == CAP_WHY_AUDIO && cap_admit(16, 1, 0, &l) == CAP_WHY_FULL && !cap_admit(15, 1, 0, &l)); }
    // the limit drops (the mixer went back to v4): nobody is stopped, nobody new comes in until fewer than 8 run
    struct cap_limit la = lim(1, 1, 0, 3, 4);
    assert(cap_admit(16, 1, 0, &la) == CAP_WHY_FULL && cap_admit(8, 1, 0, &la) == CAP_WHY_FULL && !cap_admit(7, 1, 0, &la));
    assert(cap_slot_max(&la) == 8 && cap_slot_max(&l16) == CAP_TABLE);
    memset(table, 0, sizeof table); table[12] = 1;   // one left in a high slot from before: still counted, a new one goes low
    struct cap_limit l = lim(0, 1, 0, 0, 0);
    for (int i = 0; i < 6; i++) assert(admit(&l, 1, 0) == i);
    assert(admit(&l, 1, 0) == 6 && admit(&l, 1, 0) == -1 && used() == 8);
}
static void status(void) {
    struct cap_limit l = {8, CAP_WHY_LAYOUT};   // (a word older hosts give: the store still reads it)
    struct cap_note n[3] = {{"gullrun", "refused", CAP_WHY_FULL}, {"listdemo", "waiting", CAP_WHY_FULL}, {"radio", "hidden", CAP_WHY_PLACE}};
    char b[CAP_STATUS_MAX]; int len = cap_status(b, sizeof b, &l, 8, 1, 5, n, 3);
    assert(len > 0 && (size_t)len == strlen(b));
    assert(!strcmp(b, "FBCAP 1\nlimit 8 18 layout\nused 8\nwide 1\naudio 5\nrefused gullrun full\nwaiting listdemo full\nhidden radio place\n"));
    char st[8], why[16], wl[16]; int li;
    assert(cap_status_app(b, "listdemo", st, why, &li, wl) && !strcmp(st, "waiting") && !strcmp(why, "full") && li == 8 && !strcmp(wl, "layout"));
    assert(cap_status_app(b, "radio", st, why, NULL, NULL) && !strcmp(st, "hidden") && !strcmp(why, "place"));
    assert(!cap_status_app(b, "gull", st, why, &li, wl) && li == 8);   // (whole slugs only)
    assert(!cap_status_app("", "gullrun", st, why, &li, wl) && !li && !wl[0]);
    assert(!cap_status_app(NULL, "gullrun", st, why, NULL, NULL) && !cap_status_app("FBCAP 2\n", "gullrun", st, why, NULL, NULL));
    // never past its buffer: a short one ends cleanly
    char small[40]; int m = cap_status(small, sizeof small, &l, 8, 1, 5, n, 3);
    assert(m == (int)strlen(small) && m < (int)sizeof small);
    struct cap_note many[64]; for (int i = 0; i < 64; i++) { snprintf(many[i].slug, 24, "app_with_a_long_slug_%02d", i); strcpy(many[i].state, "refused"); many[i].why = CAP_WHY_FULL; }
    m = cap_status(b, sizeof b, &l, 16, 1, 5, many, 64); assert(m == (int)strlen(b) && m < CAP_STATUS_MAX);
}
static void pages3(void) {
    assert(hp_count(0, 0) == 1 && hp_count(3, 0) == 2 && hp_count(8, 1) == 3 && hp_count(0, 4) == 1);
    // two pages: as hp_flip; three: round them both ways
    assert(hp_step(1, 1, 2) == 2 && hp_step(2, 1, 2) == 1 && hp_step(1, -1, 2) == 2 && hp_step(2, -1, 2) == 1);
    assert(hp_step(1, 1, 3) == 2 && hp_step(2, 1, 3) == 3 && hp_step(3, 1, 3) == 1);
    assert(hp_step(1, -1, 3) == 3 && hp_step(3, -1, 3) == 2 && hp_step(2, -1, 3) == 1);
    assert(hp_step(3, 1, 1) == 1 && hp_step(5, 1, 3) == 2 && hp_step(0, -1, 3) == 3);
    assert(hp_page_value3(1, 1) == 0 && hp_page_value3(2, 2) == 2 && hp_page_value3(3, 3) == 3 && hp_page_value3(2, 3) == 1);
    assert(hp_focus3(HP_FOCUS_NONE, 2) == HP_FOCUS_NONE && hp_focus3(HP_FOCUS_NONE, 3) == HP_FOCUS_NONE + HP_FOCUS_3);
    assert(hp_focus3(hp_focus_value(3, 2), 3) == HP_FOCUS_P2 + 2 + HP_FOCUS_3);
    assert(hp_focus_value(3, 0) == HP_FOCUS_P2 && hp_focus_value(3, 9) == HP_FOCUS_P2 + HP_SLOTS3 - 1 && hp_focus_value(2, 15) == HP_FOCUS_P2 + 15);   // page 3: page 2's tiles
    for (int f = 0; f < HP_FOCUS_3; f++) assert((hp_focus3(f, 3) & ~HP_FOCUS_3) == f);   // (host.c takes the flag off to compare)
}
int main(void) {
    assert(CAP_GRID <= CAP_TABLE && CAP_ICONS == CAP_TABLE && CAP_TILES == HP_SLOTS && CAP_TILES3 == HP_SLOTS3 && CAP_LEGACY == 8 && CAP_SEEN >= 2 * CAP_TABLE);
    const char *apps = "hello2\tHello\t1\nhello\tHello\t2\n";
    assert(cap_registered(apps, "hello") && cap_registered(apps, "hello2"));
    assert(!cap_registered(apps, "hell") && !cap_registered(apps, "Hello") && !cap_registered(NULL, "hello"));
    same_as_before(); reachable(); limits(); admission(); status(); pages3();
    puts("ok");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    src, exe = os.path.join(d, 'cap.c'), os.path.join(d, 'cap')
    open(src, 'w').write(harness)
    subprocess.check_call([args.cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(root / 'sdk/runtime'), src, '-o', exe])
    assert subprocess.check_output([exe]).strip() == b'ok'

# ---- the limits stay where the other sides expect them ----
proto = (root / 'sdk/runtime/proto.h').read_text()
assert re.search(r'#define PH_MAXAPPS\s+8\b', proto), 'PH_MAXAPPS stays 8 (older apps, hosts and mixers)'
cap = (root / 'sdk/runtime/capacity.h').read_text()
def define(src, name): return int(re.search(r'#define %s\s+(\d+)' % name, src).group(1))
assert define(cap, 'CAP_ICONS') == len(fw.ICON_NAMES) == define(cap, 'CAP_TABLE') == 18, 'painted icon slots: one name per app slot'
assert 'k >= ot_n()' in (root / 'sdk/runtime/owntex.c').read_text() and 'OT_NARROW' in (root / 'sdk/runtime/owntex.c').read_text(), 'an 8-slot area is never read past its eight slots'
hp = (root / 'sdk/runtime/home_pages.h').read_text()
assert define(cap, 'CAP_TILES') == define(hp, 'HP_SLOTS') == fw.PG_SLOTS == 16
assert define(cap, 'CAP_TILES3') == define(hp, 'HP_SLOTS3') == fw.PG_SLOTS3 == 8
assert define(hp, 'HP_FOCUS_3') == fw.PG_FOCUS_3 and fw.PG_FOCUS_3 > fw.PG_FOCUS_NONE
audio = (root / 'sdk/runtime/audio_proto.h').read_text()
assert define(audio, 'AUDIO_MAXAPPS') >= define(cap, 'CAP_TABLE') and define(audio, 'AUDIO_V4_APPS') == define(cap, 'CAP_LEGACY')

host = (root / 'sdk/runtime/host.c').read_text()
assert 'PH_MAXAPPS' not in re.sub(r'//[^\n]*', '', host), 'host.c sizes its table with capacity.h, not PH_MAXAPPS'
assert '#define NAPPS CAP_TABLE' in host and 'static struct app A[NAPPS];' in host
assert 'g_seen[CAP_SEEN]' in host and 'GO[CAP_GOBJ]' in host
# page 1's table (GTAB: 8 entries before the card's handles) is never written past CAP_GRID
assert re.search(r'#define GTAB\s+\(CTL \+ 0x340\)', host) and re.search(r'#define GN\s+\(CTL \+ 0x3c0\)', host)
assert 0x340 + 16 * define(cap, 'CAP_GRID') <= 0x3c0
assert 'uint64_t tab[CAP_GRID * 2]' in host and 'if (no > CAP_GRID) no = CAP_GRID;' in host
# a grid entry is never made past GO's room (they are never freed: no loop of new ones)
assert 'if (g_ngo >= CAP_GOBJ)' in host
# audio: READY through audio_host.h, the state through its encoder, v4 slots only below 8
assert 'audio_ready_version(&m.h' in host and 'audio_host_encode_slots(wire, &s, ver, (unsigned)max)' in host and 'audio_ready_slots(&m.h)' in host and 'AUDIO_V4_APPS' in host
assert 'm.h.token == AUDIO_VERSION' not in host
# painted icons: owntex's shared area keeps eight slots; anything indexed by an app slot is guarded
own = (root / 'sdk/runtime/owntex.c').read_text()
assert 'PH_MAXAPPS' not in own and 'struct ot_slot slot[CAP_ICONS];' in own
for fn in ('ot_picture', 'ot_icon_pending', 'ot_icon_coming'):
    body = own[own.index(fn + '(int k)'):]
    assert 'k >= CAP_ICONS' in body[:400], fn
assert 'k < CAP_ICONS && A[k].id == ICON_BASE' in host, 'page 2 / 3 tiles never index ICONS past the painted slots'
# A stale experimental setting must never enable three pages: the switch is another file now, and the home screen
# is only ever asked for with two pages.
assert 'apps16' not in host.replace('(phoned/apps16)', '') and 'PDIR "/eight_apps"' in host and 'access(WIDEF, F_OK) != 0' in host
want = host[host.index('static int pages_want(void) {'):]; want = want[:want.index('\n}')]
assert 'return 2;' in want and 'return 3' not in want and 'apps' not in want, 'pages_want never asks for three pages'
assert 'FB_APPS16' not in (root / 'apps/fruitbasket/layout.py').read_text()
assert 'cap_admit(apps_used(), app_find(APP_FB) != NULL' in host
assert '" hot apps nc code data live cap start\\n"' in host   # (start: dormant apps, tests/dormant_test.py)

# ---- the three-page home screen: page 2's tiles again, a third dot from the focus value ----
two, three = fw.home(pages=True), fw.home(pages=3)
assert two.bytes() != three.bytes()
def walk(n, out):
    if n[0] != 'S': return
    for c in n[3]:
        if c[0] == 'S' and c[1] == 'Path' and any(k[0] == 'B' for k in c[3]): out.append([k for k in c[3] if k[0] == 'B'][0][1].rstrip(b'\0').decode())
        walk(c, out)
paths = []
for f in three.frags:
    for n in parse(f)[1]: walk(n, paths)
assert paths.count(fw.PG_PAGE()) <= 32 and paths.count(fw.PG_FOCUS()) <= 32   # (over 32 bindings to one value: the game crashes)
for i in range(fw.PG_SLOTS): assert paths.count(fw.PG_ICON(i)) <= 32
assert not any(p.startswith('UiHomeScreenApp.') for p in paths)
with tempfile.TemporaryDirectory() as d:
    import contextlib, io
    with contextlib.redirect_stdout(io.StringIO()): fw.build(d)
    files = open(os.path.join(d, 'files.h')).read()
assert 'PROG_home_pages[]' in files and 'PROG_home_pages3[]' in files
assert '!strcmp(FILES[i].name, "homescreen_main") ? pages_want() : 0' in host, "preserve the requested page count"
assert 'PROG_home_pages3' in host and "pages == 3 ? edit_run(PROG_home_pages3" in host
print('capacity ok')
