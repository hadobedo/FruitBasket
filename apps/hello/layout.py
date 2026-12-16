#!/usr/bin/env python3
"""Hello World: the smallest useful phone app (FruitBasket example, see docs/apps.md), in FruitBasket's look
(phonekit.look). The build gives app.c a name for each live value.

make HYBRID=1 builds 0.2.0: the same counter twice, on a Native tab (these phonekit widgets, app.c) and a React Native
tab (App.jsx, sdk/react-native/embed.h). It needs the React Native SDK setup (README.md). Without HYBRID it's 0.1, C
only, as before."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../sdk/layout'))
from phonekit import App, look, portrait, ui
from phonekit.look import pt
from phonekit.ui import *
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from author import ABOUT, AUTHOR, CREDITS

HYBRID = bool(os.environ.get('HELLO_HYBRID'))   # (the Makefile sets it with HYBRID=1)

if HYBRID:
    # No nav bar, credits or footer: on the React Native page nothing may take the game's selector (the controller
    # goes to the JS there). L1 / R1 switch tabs on both pages; Circle on the React Native tab goes back to Native.
    app = App(author=AUTHOR, name='Hello World', slug='hello', glyph='APP_ICON_AI_ASSISTANT_SMALL', version='0.2.0',
              description='The smallest FruitBasket app, in C and in React Native', header=False, tab_hotkey=2,
              **look.app_args())
    # page 1: React Native (Makefile RN_PAGE := 1), slot 0 before any other picture; 384 x 640 pictures (with
    # RN_ASPECT=1 the JS lays out on 256 x 455, the screen's 9:16)
    portrait.page(app, 1, high_resolution=True)
else:
    app = App(author=AUTHOR, name='Hello World', slug='hello', glyph='APP_ICON_AI_ASSISTANT_SMALL', about=ABOUT, credits=CREDITS, version='0.1',
              description='The smallest FruitBasket app: text, buttons and a bar', **look.app_args())
    look.use(app, {0: 'Hello World'})

uptime = app.text('uptime')
taps_text = app.text('taps')
taps = app.int('taps', max=10)
target = app.int('target')
goal_reached = app.int('goal')

PREVIEW_STATES = {'complete': {'texts': {taps_text: '10 of 10'}, 'ints': {taps: 10, target: 10, goal_reached: 1}}}

def tabs():
    """Native | React Native, the current one blue and underlined; Cross on React Native opens page 1. App.jsx draws
    the same row on its page."""
    w = (look.W - 2 * pt(15)) // 2; h = pt(40)
    def seg(name, text_, current):
        k = [rect('RECT_Hilite', color=look.HILITE, radius=16, lp=FILL(), binding=focus_binding())] if not current else []
        k.append(label('TXT_' + name, text_, 'WIDGET_SUBHEADER_TEXT', CENTER(), color=look.LINK if current else look.GRAY, size=pt(17)))
        if current: k.append(rect('RECT_Underline', color=look.LINK, lp=LP(w - 2 * pt(24), 6, ha='HALIGN_CENTER', va='VALIGN_BOTTOM')))
        return panel(name, k, LP(w, h), None if current else page_link(1))
    row = stack('STACK_Tabs', [seg('TAB_Native', 'Native', True), seg('TAB_ReactNative', 'React Native', False)],
                LP(ha='HALIGN_CENTER'), horizontal=True, padding=0, behaviors=[row_nav()])
    # (a Visible binding of its own, always on here: entering the page, the selector skips it and lands on Tap me)
    return stack('STACK_TabRow', [row], LP(m=(pt(15), pt(12), pt(15), 0)), padding=0, behaviors=[nav(None)],
                 binding=bind_if('Visible', ui.PAGE(), 0))

@app.screen
def screen():
    hello = label('TXT_Hello', 'Hello, world!', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_CENTER', m=(0, pt(24), 0, pt(4))), color=look.INK, size=pt(28))
    status = look.group('Status', [
        look.cell('ROW_Uptime', 'Running for', value_binding=bind_text(uptime), focus=False),
        look.cell('ROW_Taps', 'Taps', value_binding=bind_text(taps_text), focus=False, sep=False)])
    bar = panel('PAN_Bar', [meter('METER_Taps', 864 - 2 * pt(15), 16, binding=bind_meter(taps, target))], LP(h=pt(24), m=(pt(15), pt(10), pt(15), 0)))
    actions = look.group('Actions', [
        look.cell('ROW_Tap', 'Tap me', text_color=look.LINK, ev='HELLO_TAP'),
        look.cell('ROW_Reset', 'Reset', text_color=look.RED, ev='HELLO_RESET', sep=False)])
    goal = label('TXT_Goal', 'Ten taps - nice!', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER', m=(0, pt(18), 0, 0)), color=look.LINK, size=pt(17),
                 binding=bind_alpha(goal_reached, {0: 0, 1: 100}))
    top = [hello] + ([tabs()] if HYBRID else [])
    return stack('STACK_Hello', top + [look.section('TXT_Status', 'Status'), status, bar, look.section('TXT_Actions', 'Actions'), actions, goal, look.made_with()], LP(), padding=0)

if __name__ == '__main__':
    app.main()
