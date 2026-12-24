#!/usr/bin/env python3
"""FGNG: FGNG's frame generation settings on the phone, in the look of FGNG's own settings page (its web/index.html:
the sunset FGNG mark, violet rows with FGNG's short text of each setting, pink section titles that fold, switches). Nothing about FGNG's settings is in this app: app.c reads them from FGNG's own settings page on the console
(its table, values and changes), so a setting FGNG adds shows here too.

Every page is the live line over one list (ui.list_view(adjust=True): D-pad Left / Right step a setting, Cross steps
it on or folds a section). A choice shows all its options under its name, the chosen one gold. TEXT(0): the live line (fps, state, FGNG's version); what a change did comes as a PS5 toast."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../sdk/layout'))
from phonekit import App, look, ui
from phonekit.look import pt
from phonekit.ui import *
from phonekit.ui import bind, kid
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from author import ABOUT, AUTHOR

MAXROWS = 21                   # list rows on a page (app.c MAXROWS): the most, Patches, has 21; more would pass 512 KB
PT = pt(14)
# FGNG's sections on four pages (app.c TAB_OF)
TABS = [('Frame Gen', 'sparkle'), ('Tuning', 'sliders'), ('Patches', 'patch'), ('Upscaling', 'expand')]
W = 864
X = pt(16)                     # text inset

# FGNG's page's colours as the game's named ones (sdk/tools/render.py STYLE_MAP): its pink mark, gold, the dim violet
PINK, GOLD, DIM = 'COLOR_THEME_ACCENT_PRIMARY', 'COLOR_VALUE_WARNING', 'COLOR_PURPLE'
INK, NIGHT = 'COLOR_PURE_WHITE', 'COLOR_PURE_BLACK'

# About: FGNG is Sword's (his links first); this app is mine
FGNG_ABOUT = dict(by='FGNG by Swordpdf', also='App + FruitBasket SDK by Nicks_Works', links_title='FGNG by Swordpdf',
                  links=[('GitHub', 'Swordpdf', 'https://github.com/Swordpdf'), ('X', '@sword_pdf', 'https://x.com/sword_pdf'),
                         ('Ko-fi', 'sword95', 'https://ko-fi.com/sword95')],
                  more_links=[('App + FruitBasket SDK by Nicks_Works', ABOUT['links'])])
CREDITS2 = [['FGNG by', ('x', '@Sword_PDF')], ['FruitBasket by', ('x', '@Nicks_Works'), ('github', 'hadobedo')]]
HERE = os.path.dirname(os.path.abspath(__file__))
ICON = os.path.join(HERE, '../mvfg/icon.png')
app = App(author=AUTHOR, name='FGNG', slug='fgng', glyph='APP_ICON_CAMERA_SMALL', icon=ICON, about=FGNG_ABOUT, credits=CREDITS2, version='1.0.1',
          changes='Says when settings are paused after Rest Mode', requires=[('FGNG', 'github.com/Swordpdf/ps5-fgng')], depends=['ps5_fgng'], replaces=['mvfg'],
          description="FGNG's frame generation settings on the phone", close_on_exit=True, no_credits=(0,), tab_hotkey=len(TABS), tab_keys=True,
          **dict(look.app_args(), header_bg=NIGHT, background=NIGHT, credits_color=DIM, footer_height=look.TAB_H))


# ---- pictures: FGNG's mark and the sky behind it (drawn here: tools/gen_sunset.py of FGNG makes the mark) ----
def mark():
    """FGNG's sunset mark, cut to its letters (fgng_mark.png, made by FGNG's tools/gen_sunset.py; GPL-3.0, FGNG's),
    stretched to fill the square texture: drawn stretched back (image(fill=True)) at its own shape, it keeps all of the
    texture's pixels instead of a 256 x 77 band."""
    from PIL import Image
    return Image.open(os.path.join(HERE, 'fgng_mark.png')).convert('RGBA').resize((256, 256), Image.LANCZOS)

def sky():
    """The page's top: FGNG's page's gradient (#220a48 -> #3a1060 -> #160830), fading to the page's black."""
    from PIL import Image
    stops = [(0.0, (34, 10, 72)), (0.35, (58, 16, 96)), (0.75, (22, 8, 48)), (1.0, (0, 0, 0))]
    im = Image.new('RGBA', (8, 128))
    for y in range(128):
        t = y / 127
        for (a, ca), (b, cb) in zip(stops, stops[1:]):
            if a <= t <= b:
                f = (t - a) / (b - a); im.paste(tuple(int(ca[i] + (cb[i] - ca[i]) * f) for i in range(3)) + (255,), (0, y, 8, y + 1)); break
    return im.resize((128, 128))

SKY_H = pt(100)
MARK_W, MARK_H = pt(120), pt(36)   # (the mark's own shape, 546 x 164)


# ---- the bars ----
def nav_items():
    """The nav bar: the credits at the left, About on the right (Back on the About page)."""
    n = app.current_page
    if n == ui.ABOUT:
        return [label('TXT_Title', 'About', 'WIDGET_HEADER_TEXT', CENTER(), color=INK, size=44),
                look.bar_button(app, 'Back', 'Back', [focusable(), selectable(ui.UP)], chevron=True)]
    # the credits as every FruitBasket app's credits bar draws them (app.credits_row: capitals, gray), two lines at
    # the left, low in the bar: FGNG's (Sword's) first, larger and white (no GitHub handle here: About
    # has it); FGNG's mark is on the sky under the bar (status)
    from phonekit.app import text_w
    col0 = int(max(text_w('FGNG BY', 28), text_w('FRUITBASKET BY', 20))) + 12   # the logos and handles in one column
    rows = [stack('STACK_Credits', [app.credits_row(size=28, color=INK, line=0, left=0, upto=2, col0=col0, logo_size=26),
                                    app.credits_row(size=20, color=look.GRAY, line=1, left=0, upto=2, col0=col0, logo_size=26)],
                  LP(ha='HALIGN_LEFT', va='VALIGN_BOTTOM', m=(pt(10), 0, 0, pt(5))), padding=2)]
    return rows + [look.bar_button(app, 'About', app.about_label, page_link(ui.ABOUT, n), right=True)]

TAB = INT(2)   # the tab shown (app.c): one screen, its list filled per tab (four pages of 32 rows each passed the host's 512 KB)
def tab_bar():
    """look's tab bar in FGNG's colours: the shown tab pink, the others the dim violet, on black under a pink line. A tab
    posts NG_TAB<i> (app.c fills the list with its sections); the main screen only (About has Back)."""
    if app.current_page != 0: return []
    w = W // len(TABS); items = []
    for i, (label_, kind) in enumerate(TABS):
        def look_(cur):
            c = PINK if cur else DIM
            return [image('IMG_Tab', app.picture(look.icon(kind), 128, fit=True), LP(pt(28), pt(28), ha='HALIGN_CENTER', m=(0, pt(5), 0, 0)), color=c),
                    label('TXT_Tab', label_, 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER', va='VALIGN_BOTTOM', m=(0, 0, 0, pt(3))), color=c, size=pt(10))]
        on = panel('PAN_On', look_(True), FILL(), binding=bind_alpha(TAB, {i: 100}, default=0))
        hi = rect('RECT_Hilite', color=PINK, alpha=22, radius=pt(10), lp=LP(m=(pt(6), pt(3), pt(6), pt(3))), binding=focus_binding())
        items.append(panel('TAB_%d' % i, [hi] + look_(False) + [on], LP(w, look.TAB_H), [focusable(), selectable(event('NG_TAB%d' % i)), ui.focus_event('NG_TABF')]))
    tabs_ = stack('STACK_Tabs', items, LP(ha='HALIGN_CENTER'), horizontal=True, padding=0, behaviors=[row_nav(restore=True)])
    return [panel('PAN_TabBar', [rect('RECT_TabBg', color=NIGHT, lp=FILL()), rect('RECT_TabTop', color=PINK, alpha=35, lp=LP(h=3)), tabs_],
                  LP(h=look.TAB_H, va='VALIGN_BOTTOM'))]

app.header_items = nav_items
app.footer_items = tab_bar


# ---- the rows: one list (ui.list_view, the host's rows), the same on every page; app.c fills it per page ----
# A row's icon says what it is (app.c K_*), and with it its height (list_view looks): a switch or a number with a text
# under its name (app.c's own, only where the name doesn't say enough) of two lines (a taller row) or one, one without
# (the name in the middle), a choice (its options as one line under its name, the chosen one pink, the others gray), a
# section's title open / folded. Ordered so each part's rows are one range (a binding compares once; nested panels
# make a range). The host's icon int is 1 + the app's (0: the row is hidden).
K_SWITCH_D2, K_SWITCH_D, K_SWITCH, K_NUMBER, K_NUMBER_D, K_CHOICE, K_OPEN, K_SHUT = range(1, 9)
ROW_H, ROW_HD = pt(50), pt(64)

def setting(r, tall):
    """A setting's row: its cell, name, switch or number, its text under the name (tall: up to two lines)."""
    kind = lambda k, op=None: bind_if('Visible', r.icon, k + 1, op=op)
    between = lambda name, lo, hi, kids: panel(name, [panel(name + '2', kids, FILL(), binding=kind(hi, 'LESS_EQUAL'))], FILL(), binding=kind(lo, 'GREATER_EQUAL'))
    sh, kn = pt(24), pt(24) - 8   # a switch: a dark pill; on, a deep pink one with its white knob at the right
    sw = panel('PAN_Sw', [rect('RECT_SwOff', color='COLOR_GRAY_XDARK', radius=sh // 2, lp=FILL()),
                          rect('RECT_SwOn', color=PINK, alpha=45, radius=sh // 2, lp=FILL(), binding=bind_if('Visible', r.value, 1)),
                          rect('RECT_Knob', color='COLOR_GRAY_MID', radius=kn // 2, lp=LP(kn, kn, ha='HALIGN_LEFT', va='VALIGN_CENTER', m=(4, 0, 0, 0)), binding=bind_if('Visible', r.value, 0)),
                          rect('RECT_KnobOn', color=INK, radius=kn // 2, lp=LP(kn, kn, ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, 4, 0)), binding=bind_if('Visible', r.value, 1))],
               LP(pt(40), sh, ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, X, 0)))
    b = bind('RawText', r.value); kid(b, 'LinkRequests')[3][0][3].append(ui._typed('Converter', 'rage__fwuiIntValueConversion', ui.AI('MaxValue', 99999)))
    if tall: desc = lambda n, right: label(n, ' ', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_TOP', m=(X, pt(26), right, 0)), color=DIM, size=pt(11),
                                           binding=bind_text(r.subtitle), wrap=True)
    else: desc = lambda n, right: label(n, ' ', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_BOTTOM', m=(X, 0, right, pt(8))), color=DIM, size=pt(11),
                                        binding=bind_text(r.subtitle), ellipsis=True)
    number = [label('TXT_Num', ' ', 'WIDGET_SUBHEADER_TEXT', LP(pt(70), ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, X + pt(16), 0)), color=GOLD, size=PT,
                    halign='CENTER', binding=b),
              label('TXT_NumL', '<', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, X + pt(86), 0)), color=PINK, size=PT),
              label('TXT_NumR', '>', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, X, 0)), color=PINK, size=PT),
              desc('TXT_NumDesc', pt(130))]
    name = lambda n, va, top: label(n, ' ', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_LEFT', va=va, m=(X, top, pt(130), 0)), color=INK, size=PT,
                                    binding=bind_text(r.title), ellipsis=True)
    out = [rect('RECT_Cell', color=DIM, alpha=16, lp=FILL()),
           rect('RECT_Sep', color=PINK, alpha=14, lp=LP(h=3, va='VALIGN_BOTTOM', m=(X, 0, 0, 0)))]
    if tall:
        return out + [name('TXT_Name', 'VALIGN_TOP', pt(7)),
                      sw, desc('TXT_SwDesc', pt(76))]   # (a switch's only: a number's text is kept to one line, for the 512 KB)
    # one line or none: the name at the top over its text or options, else in the middle
    return out + [panel('PAN_NameS', [name('TXT_NameS', 'VALIGN_TOP', pt(7))], FILL(), binding=kind(K_SWITCH_D)),
                  panel('PAN_NameN', [name('TXT_NameN', 'VALIGN_TOP', pt(7))], FILL(), binding=kind(K_NUMBER_D, 'GREATER_EQUAL')),
                  between('PAN_Bare', K_SWITCH, K_NUMBER, [name('TXT_NameB', 'VALIGN_CENTER', 0)]),
                  between('PAN_Switch', K_SWITCH_D, K_SWITCH, [sw, desc('TXT_SwDesc', pt(76))]),
                  between('PAN_Number', K_NUMBER, K_NUMBER_D, number),
                  panel('PAN_Choice', [label('TXT_Choice', ' ', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_BOTTOM', m=(X, 0, X, pt(8))), color=INK, size=pt(12),
                                             binding=bind_text(r.subtitle), rich=True, fit=True)], FILL(), binding=kind(K_CHOICE))]

TITLE_H = pt(26)
def title_row(r):
    """A section's title: a short row, its name in pink caps over a pink line, − open / + folded."""
    kind = lambda k: bind_if('Visible', r.icon, k + 1)
    return [label('TXT_Title', ' ', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_BOTTOM', m=(X, 0, pt(60), pt(6))), color=PINK, size=pt(12),
                  binding=bind_text(r.title), ellipsis=True),
            rect('RECT_Line', color=PINK, alpha=55, lp=LP(h=3, va='VALIGN_BOTTOM', m=(X, 0, X, pt(2)))),
            label('TXT_Open', '\u2212', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_RIGHT', va='VALIGN_BOTTOM', m=(0, 0, X, pt(3))), color=GOLD, size=pt(16),
                  binding=kind(K_OPEN)),
            label('TXT_Shut', '+', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_RIGHT', va='VALIGN_BOTTOM', m=(0, 0, X, pt(3))), color=GOLD, size=pt(16),
                  binding=kind(K_SHUT))]

def status():
    """Under the bar, on FGNG's sky: FGNG's mark, the live line under it (fps, the state and FGNG's version)."""
    mark_ = image('IMG_Mark', app.picture(mark(), 256), LP(MARK_W, MARK_H, ha='HALIGN_CENTER', va='VALIGN_TOP', m=(0, pt(8), 0, 0)), fill=True)
    live = label('TXT_Live', ' ', 'WIDGET_SUBHEADER_TEXT', LP(W - 2 * X, ha='HALIGN_CENTER', m=(0, pt(8) + MARK_H + pt(6), 0, 0)), color=INK, size=pt(14),
                 halign='CENTER', binding=bind_text(TEXT(0)), wrap=True, rich=True)
    return panel('PAN_Status', [image('IMG_Sky', app.picture(sky(), 128), LP(W, SKY_H), fill=True), mark_, live], LP(W, SKY_H))

def menu():
    """Every page: the live line, then the list (the same on all four: app.c fills it per page)."""
    lst = ui.list_view('LIST_NG', rows=MAXROWS, looks=[(ROW_HD, K_SWITCH_D2, K_SWITCH_D2, lambda r: setting(r, True)), (ROW_H, K_SWITCH_D, K_CHOICE, lambda r: setting(r, False)),
                       (TITLE_H, K_OPEN, K_SHUT, title_row)], w=W, row_h=ROW_H, gap=0, adjust=True, bg=NIGHT, focus_bg=PINK, focus_alpha=24,
                       radius=pt(8), lp=LP(W, ha='HALIGN_CENTER'))
    return stack('STACK_Menu', [ui.scroll_stop('STOP_Top', status()), lst], LP(W), padding=0)   # (Up from the list: back to the mark)

@app.screen
def main_page():
    return menu()

if __name__ == '__main__':
    app.main()
