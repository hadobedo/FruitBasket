"""Home screen focus ownership after a page change (0.3.0): Cross on an app's icon must never reach the card's controls.

The bug (console log, 00:28:00-15): D-pad off a page's end (or L1 / R1) hid the page that had the focus; the game gave
the selector to the card's controls, and the page's setFocus moved the D-pad on without taking it back. The control
stayed lit next to the icon and took Cross ("card button 1 -> fruityfish" with MVFG focused on page 2). The fix:

  - the layout: the home grid's and page 2's setFocus take the screen's focus (NAV_FLAGS_TAKE_..., as app pages do);
    the game's own list (WPAN_AppList) gets no NavData (any changes how it moves); page-2 tiles still have no Cross of
    their own (a selectable on a tile took Cross from the whole home screen and was behind phone-close crashes)
  - the card's controls post a focus event; phoned lets a control's Cross through only while the card or a control
    had the last home focus (host.c card_owner), so a control left lit can't act for the app the player is on.

Usage: python tests/home_focus_test.py [--cc clang]. With GTA6_UI_DIR set it also checks the edited game file.
"""
import argparse
import contextlib
import io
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
from phonekit.game import joaat, kids, kid, text, attr
from phonekit.rbftree import parse

TAKE = 'NAV_FLAGS_TAKE_NAVIGABLE_FOCUS_ON_FOCUS_HINT'

# ---- the layout ----
def behaviors(n): return [b for bs in kids(n, 'BehaviorSet') for b in kids(kid(bs, 'Behaviors'), 'Item')]
def btype(b): return attr(b, 'type').decode('latin1')[2:] if isinstance(attr(b, 'type'), bytes) else attr(b, 'type')
def types(n): return [btype(b) for b in behaviors(n)]

assert TAKE == ui.TAKE and TAKE in fw.GRID_NAV and TAKE in fw.P2_NAV and TAKE not in fw.GRID_NAV_WAS
row = fw._card_controls(ctl_focus=True)
btns = []
def find_btns(n):
    if n[0] != 'S': return
    if n[1] == 'Item' and kids(n, 'Name') and text(kid(n, 'Name')).startswith('BTN_CCtl'): btns.append(n)
    for c in n[3]: find_btns(c)
find_btns(row)
assert len(btns) == 3
for i, b in enumerate(btns):
    t = types(b)
    assert t.count('uiScreenSelectableBehavior') == 1 and 'uiScreenFocusableBehavior' in t, t   # still the player's buttons
    ev = [x for x in behaviors(b) if btype(x) == 'uiFocusedScriptEventBehavior']
    assert len(ev) == 1 and text(kid(ev[0], 'HashParameter')) == fw.CARD_CTL_FOCUS, i
for i in range(fw.PG_SLOTS):   # no per-tile Cross (crashes on phone close; a tile's selectable takes every Cross)
    assert 'uiScreenSelectableBehavior' not in types(fw._pg_tile(i)), i

# the programs: TAKE only with pages (the program without pages leaves the grid's flags as they were)
paged, plain = fw.home(pages=True).bytes(), fw.home().bytes()
assert fw.GRID_NAV.encode() in paged and fw.P2_NAV.encode() in paged and TAKE.encode() not in plain
assert fw.CARD_CTL_FOCUS.encode() in paged and fw.CARD_CTL_FOCUS.encode() not in plain   # without pages: the console-tested program, byte for byte (owntex_test)
plain_btns = []
def find_plain(n):
    if n[0] != 'S': return
    if n[1] == 'Item' and kids(n, 'Name') and text(kid(n, 'Name')).startswith('BTN_CCtl'): plain_btns.append(n)
    for c in n[3]: find_plain(c)
find_plain(fw._card_controls())
assert len(plain_btns) == 3 and not any('uiFocusedScriptEventBehavior' in types(b) for b in plain_btns)

# the hashes phoned is built with
with tempfile.TemporaryDirectory() as d:
    with contextlib.redirect_stdout(io.StringIO()): fw.build(d)
    files = open(os.path.join(d, 'files.h')).read()
ctl = joaat(fw.CARD_CTL_FOCUS.lower())
assert '#define CARD_CTL_FOCUS_HASH 0x%08xu' % ctl in files
card = int(re.search(r'#define CARD_FOCUS_HASH 0x([0-9a-f]+)u', files).group(1), 16)
ev = [int(x, 16) for x in re.search(r'CARD_EV_HASH\[3\] = \{([^}]*)\}', files).group(1).replace('u', '').split(',')]
pg = [int(x, 16) for x in re.search(r'PG_FOCUS_HASH\[16\] = \{([^}]*)\}', files).group(1).replace('u', '').split(',')]
assert ctl not in pg + ev + [card] and not (0x1000 <= ctl <= fw.ICON_BASE + 64)   # never an app id or a tile

# with the game's files: the edited home screen itself
if os.environ.get('GTA6_UI_DIR'):
    from phonekit.edits import apply
    from phonekit.game import original
    for prog in (paged, fw.home(pages=3).bytes()):
        top, t = parse(apply(prog, original(fw.F_HOME)))
        named = {}
        def walk(n):
            if n[0] != 'S': return
            if n[1] == 'Item' and kids(n, 'Name'): named.setdefault(text(kid(n, 'Name')), []).append(n)
            for c in n[3]: walk(c)
        for n in t: walk(n)
        def nav(name):
            b = [x for x in behaviors(named[name][0]) if btype(x) == 'uiScreenNavigationBehavior']
            assert len(b) == 1, name; return [text(kid(d, 'Flags')) for d in kids(b[0], 'NavData')]
        assert nav('GRD_HomeScreenContent') == [fw.GRID_NAV]
        assert nav('WPAN_Custom_Page2') == [fw.P2_NAV]
        assert nav('WPAN_AppList') == []                       # the game's list moves as it always did
        assert nav('PAN_Widget_Container') == []               # Reminders untouched
        for i in range(3): assert len(named['BTN_CCtl%d' % i]) == 1   # focusables need distinct names
    print('home focus: game file checked')

# ---- phoned: the card's controls act only for the card ----
host = (root / 'sdk/runtime/host.c').read_text()
def function(name):
    start = host.index('static int ' + name + '(')
    return host[start:host.index('\n', start) + 1]
gf = host[host.index('static void grid_focus('):]
assert 'card_owner(e4[2]);' in gf[:gf.index('\n}')], 'every home focus (icon, tile, widget, card) sets the owner'
oe = host[host.index('static void on_event('):]
oe = oe[:oe.index('\n}\n')]
m = re.search(r'\n(\s*if \(e4\[1\] == EV_FOCUS && e4\[2\] == CARD_CTL_FOCUS_HASH\)[^\n]*)', oe)
assert m and oe.index(m.group(1)) < oe.index('if (e4[1] == EV_FOCUS) {'), 'a control focus is mapped before the grid path'
cardloop = re.search(r'\n(\s*for \(int j = 0; j < 3; j\+\+\) if \(g_card >= 0 && \(e4\[1\] == CARD_EV_HASH\[j\].*?send_event\(&A\[g_card\], PH_EV_CARD \+ j\); return; \})\n', oe, re.S).group(1)
assert cardloop.index('g_cardown') < cardloop.index('send_event'), 'the guard comes before the card app is told'
ps = host[host.index('static void pages_served(int pages) {'):]; assert 'g_cardctl = 1;' in ps[:ps.index('\n}')]
pl = host[host.index('static void pages_lost(int game) {'):]; assert 'g_cardctl = 0;' in pl[:pl.index('\n}')]   # a new game: not known again

harness = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define L(...) ((void)0)
#define EV_FOCUS 0x984750e7u
#define CARD_FOCUS_HASH 0x%08xu
#define CARD_CTL_FOCUS_HASH 0x%08xu
static const uint32_t CARD_EV_HASH[3] = {0x%08xu, 0x%08xu, 0x%08xu};
#define PH_EV_CARD 100
struct app { const char *slug; }; static struct app A[1] = {{"fruityfish"}};
static int g_card = 0, sent = -1, g_cardctl;
static void send_event(struct app *a, int ev) { (void)a; sent = ev; }
%s
static void focus(uint32_t h) {   // on_event's focus path, as far as the owner goes (grid_focus calls card_owner)
    uint32_t e4[4] = {0, EV_FOCUS, h, 0};
    %s
    card_owner(e4[2]);
}
static void card_select(const uint32_t e4[4]) {   // on_event's card-button branch, as host.c has it
    %s
}
static int select_(int j) {        // Cross on control j: what the card app is sent (-1: nothing)
    uint32_t e4[4] = {0, 0xb841988cu, CARD_EV_HASH[j], (uint32_t)j}; sent = -1;
    card_select(e4);
    return sent;
}
int main(void) {
    // a home screen without the controls' focus (no pages, or served by an older phoned this game): as before
    focus(0x1403u); assert(select_(1) == PH_EV_CARD + 1);
    g_cardctl = 1;   // (pages_served: this phoned served the paged home screen)
    // the log, 00:28:00: page 2 entered by the D-pad (the game put the selector on a control, no event said so), the
    // tiles' focus (MVFG 0x1403), Cross: the lit play/pause posted its select. It must not reach FruityFish.
    focus(0x5040ed56u); focus(0x1403u);
    assert(select_(1) == -1);
    // 00:28:14: Reminders (id 0) focused, play/pause's select: nothing
    focus(0); assert(select_(1) == -1);
    // the player on the card, then Down to the controls: every button works
    focus(CARD_FOCUS_HASH); assert(select_(0) == PH_EV_CARD + 0);
    focus(CARD_CTL_FOCUS_HASH); assert(select_(1) == PH_EV_CARD + 1 && select_(2) == PH_EV_CARD + 2);
    // straight up from an icon onto a control (raycast: no card focus first)
    focus(0x1404u); focus(CARD_CTL_FOCUS_HASH); assert(select_(2) == PH_EV_CARD + 2);
    // L1 / R1 / D-pad: the new page's icon takes the focus: the control's Cross is the player's no more
    focus(0x96cdfa73u); focus(0x1405u); assert(select_(1) == -1);
    // a control's own focus also says the home screen has them (a phoned that took over mid-game)
    g_cardctl = 0; focus(CARD_CTL_FOCUS_HASH); assert(g_cardctl == 1 && select_(0) == PH_EV_CARD + 0);
    focus(0x1403u); assert(select_(0) == -1);
    return 0;
}
''' % (card, ctl, ev[0], ev[1], ev[2], 'static int g_cardown;\n' + function('card_owner'),
       m.group(1).strip(), cardloop.strip())
with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / 'focus'
    subprocess.run([args.cc, '-std=c11', '-Wall', '-Werror', '-Wno-unused-function', '-xc', '-', '-o', exe], input=harness, text=True, check=True)
    subprocess.check_call([exe], cwd=d)
print('home focus ok')
