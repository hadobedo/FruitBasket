#!/usr/bin/env python3
"""Pixel checks for the React Native frames hybrid_test.h wrote (make HYBRID=1 test): hybrid_check.py <frames dir>.
Decodes each <name>.bc7 (384 x 640, what the phone shows) to <name>.png, puts them side by side in sheet.png, and
checks what each must show: the progress bar's fill, the "Ten taps" line, which row is selected and that the uptime
ticks. Positions are App.jsx's layout in 256 x 455 (RN_ASPECT=1), scaled to the 384 x 640 pictures."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'sdk' / 'layout'))
from phonekit.portrait import decode_frame

W, H = 384, 640                               # the pictures
def X(x): return round(x * W / 256)           # App.jsx's 256 x 455 layout -> pictures
def Y(y): return round(y * H / 455)
BAR = slice(Y(190), Y(210))                   # the progress bar's rows (found inside these)
UPTIME = (Y(119), Y(154))                     # the "Running for" row
TAP, RESET = (Y(237), Y(270)), (Y(272), Y(305))   # the action rows
GOAL = slice(Y(312), Y(345))                  # "Ten taps - nice!"
SELECTED, CELL = (57, 57, 59), (29, 29, 31)   # a selected row's background, an unselected one's (decoded)

# frame: (taps, selected row) as hybrid_test.h leaves them
FRAMES = {'rn-3': (3, 'tap'), 'rn-5': (5, 'tap'), 'rn-5-reset-selected': (5, 'reset'), 'rn-0': (0, 'reset'),
          'rn-10': (10, 'tap'), 'rn-uptime-a': (11, 'tap'), 'rn-uptime-b': (11, 'tap'), 'rn-11-back': (11, 'tap'),
          'rn-1': (1, 'tap'), 'rn-native-selected': (0, 'native')}

def link(a): return (a[..., 2] > 180) & (a[..., 0] < 80) & (a[..., 1] > 90) & (a[..., 1] < 170)   # #0a84ff
def track(a): return (np.abs(a - (45, 45, 47)).max(axis=-1) <= 6)                                  # #2c2c2e

def main(folder):
    folder = Path(folder); fails = []
    images = {}
    for name in FRAMES:
        path = folder / (name + '.bc7')
        if not path.exists(): fails.append('%s: no frame' % name); continue
        im = decode_frame(path.read_bytes()); im.save(path.with_suffix('.png'))
        images[name] = np.asarray(im).astype(int)
    for name, (taps, selected) in FRAMES.items():
        a = images.get(name)
        if a is None: continue
        band = a[BAR, X(12):X(244)]
        rows = [r for r in range(band.shape[0]) if (link(band[r]) | track(band[r])).sum() > X(200)]
        if len(rows) < 4: fails.append('%s: no progress bar' % name); continue
        fill = np.mean([link(band[r]).sum() / (link(band[r]) | track(band[r])).sum() for r in rows])
        if abs(fill - min(taps, 10) / 10) > .03: fails.append('%s: bar %.2f full, want %.1f' % (name, fill, min(taps, 10) / 10))
        goal = link(a[GOAL]).sum() > 2 * X(100)
        if goal != (taps >= 10): fails.append('%s: "Ten taps" line %s' % (name, 'shown' if goal else 'hidden'))
        tab = tuple(a[Y(60), X(20)])   # the Native tab: lit only while selected
        if max(abs(x - y) for x, y in zip(tab, SELECTED if selected == 'native' else (1, 1, 1))) > 4:
            fails.append('%s: Native tab %s' % (name, 'not lit' if selected == 'native' else 'lit'))
        for row, (y0, y1) in (('tap', TAP), ('reset', RESET)):
            bg = tuple(a[(y0 + y1) // 2, X(240)])
            want = SELECTED if row == selected else CELL
            if max(abs(x - y) for x, y in zip(bg, want)) > 4: fails.append('%s: %s row background %s, want %s' % (name, row, bg, want))
    a, b = images.get('rn-uptime-a'), images.get('rn-uptime-b')
    if a is not None and b is not None:
        ys = np.nonzero((a != b).any(axis=(1, 2)))[0]
        if not len(ys): fails.append('uptime: the frame didn\'t change')
        elif ys.min() < UPTIME[0] or ys.max() > UPTIME[1]: fails.append('uptime: rows %d..%d changed, want only the uptime row' % (ys.min(), ys.max()))
    if images:
        sheet = Image.new('RGB', (len(images) * (W + 10) - 10, H), '#444')
        for i, im in enumerate(images.values()): sheet.paste(Image.fromarray(im.astype(np.uint8)), (i * (W + 10), 0))
        sheet.save(folder / 'sheet.png')
    for f in fails: print('FAIL', f)
    print('hello hybrid frames: %d checked, %d failures (%s)' % (len(images), len(fails), folder / 'sheet.png'))
    return 1 if fails else 0

if __name__ == '__main__':
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else 'build/hybrid/frames'))
