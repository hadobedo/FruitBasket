#!/usr/bin/env python3
"""FruitBasket's Tweaks page (page 7): Home's nav bar has Tweaks on the left and Settings on the right (one Left / Right
row), Tweaks holds District Title Cards (the area names switch, moved off Settings), Back / Circle go to Home, and
app.c keeps the same setting (on unless phoned/no_area_names exists, the file host.c checks) on INT(4) for page 7.
Settings keeps its audio rows and Dark Mode. Run from the repo root: python3 tests/tweaks_page_test.py"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LAY = (ROOT / 'apps/fruitbasket/layout.py').read_text(encoding='utf-8')
APP = re.sub(r'//[^\n]*', '', (ROOT / 'apps/fruitbasket/app.c').read_text(encoding='utf-8'))
HOST = (ROOT / 'sdk/runtime/host.c').read_text(encoding='utf-8')

def func(src, start):
    i = src.index(start); j = src.find('\n@app.', i + 1); k = src.find("\nif __name__", i + 1)
    return src[i:min(x for x in (j, k) if x > 0)]

# ---- layout.py ----
assert "7: 'Tweaks'" in LAY and re.search(r'PARENT = \{[^}]*\b7: 0\b', LAY), 'Tweaks: titled, Back / Circle to Home'
home_bar = LAY[LAY.index('if n == 0:'):LAY.index('if n in PARENT:')]
assert home_bar.index("btn('Tweaks'") < home_bar.index("btn('Settings'"), 'Home: Tweaks left of Settings'
assert 'page_link(7, n)' in home_bar and 'page_link(6, n)' in home_bar
assert home_bar.count("stack('STACK_Bar'") == 1 and 'row_nav()' in home_bar, 'Home: both buttons in one Left / Right row'

tweaks = func(LAY, '@app.page(7)')
assert "'FB_AREAS'" in tweaks and "'District Title Cards'" in tweaks, 'Tweaks: the District Title Cards switch'
assert 'bind_alpha(INT(4), {1: 100}, default=0)' in tweaks, 'Tweaks: the switch shows INT(4)'
settings = func(LAY, '@app.page(6)')
assert 'FB_AREAS' not in settings and 'TWEAKS' not in settings, 'Settings: no area names switch any more'
for ev in ('FB_AUDIO_TV', 'FB_AUDIO_PAD', 'FB_AUDIO_DELAY', 'FB_DARK'):
    assert "'%s'" % ev in settings, 'Settings keeps ' + ev
assert 'v & 2' in settings, 'Dark Mode: INT(2) bit 1'

# ---- app.c ----
assert int(re.search(r'#define PG_TWEAKS (\d+)', APP).group(1)) == 7
assert 'ev <= PHONE_EV_PAGE(PG_TWEAKS)' in APP, 'page 7 opens as a page'
assert 'if (g_page == PG_TWEAKS) phone_int(4, access(AREAS_OFF, F_OK) != 0);' in APP, 'Tweaks: INT(4) on unless the file exists'
assert '(g_page == PG_AUDIO) { phone_int(4' not in APP, 'Settings: INT(4) left alone'
assert 'g_page == PG_AUDIO && ev < 0xe0 && ev != EV_FB_DARK)' in APP, 'Settings: audio events, Dark Mode ours'
case = re.search(r'case EV_FB_AREAS: \{.*?break; \}', APP, re.S).group(0)
assert 'access(AREAS_OFF, F_OK) != 0' in case and 'unlink(AREAS_OFF)' in case and 'phone_int(4, !on)' in case
# the same file host.c checks (phoned/no_area_names): an existing setting carries over, default on
assert re.search(r'#define AREAS_OFF FB_ROOT "/phoned/no_area_names"', APP)
assert re.search(r'#define AREA_OFF PDIR "/no_area_names"', HOST)
print('tweaks_page: ok')
