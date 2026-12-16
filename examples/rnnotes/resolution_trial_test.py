"""Desktop proof for ResolutionTrial.jsx in three output modes, each built in its own folder under $OUT (default
$TMPDIR/resolution-trial; RESOLUTION_TRIAL_OUT overrides; never examples/rnnotes/build):
- default: 256 x 512 (this folder's layout.py, screen(app)),
- hd: 384 x 640, the console's current picture layout. Built from a scratch app folder ($OUT/hd-app) whose layout.py
  calls screen(app, high_resolution=True); examples/rnnotes and the SDK stay as they are,
- native: 512 x 1024 (RN_NATIVE=1, desktop only).
Each runs the SDK's desktop rn-test (open/down/right/left) and checks that:
- open and down match (frame A, idle), right and left match (frame B, idle), A and B differ in every one of the eight
  128 x 128 layout cells,
- every cell shows its frame's marker colour at its top-left marker and bottom-right corner square.
Layout units map to output pixels with separate x and y scales (hd is 1.5 x 1.25).
Writes <mode>/run/build/{open,down,right,left}.png, <mode>/ab.png (A | B), and compare/{A,B}.png: hd | native, both
stretched to the phone's 864 x 1536 panel with the same plain bilinear filter (no sharpening), plus compare/*-crop.png
(the top two rows of cells, 2x nearest-neighbour). Run from anywhere: python3 <this file>
"""

import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SDK = HERE.parents[1] / "sdk"
sys.path.insert(0, str(SDK / "layout"))
from phonekit.portrait import decode_frame  # noqa: E402
from PIL import Image, ImageChops, ImageDraw, ImageStat  # noqa: E402

MARK = {"A": (0xff, 0xd3, 0x4d), "B": (0x4d, 0xd2, 0xff)}
OUT = Path(os.environ.get("RESOLUTION_TRIAL_OUT")
           or Path(os.environ.get("TMPDIR") or Path.home() / ".cache" / "tmp") / "resolution-trial")
PANEL = (864, 1536)  # the phone's portrait panel (portrait.py)
SIZE = {"default": (256, 512), "hd": (384, 640), "native": (512, 1024)}

HD_LAYOUT = f"""import sys
sys.path.insert(0, {str(SDK / 'layout')!r})
from phonekit import App, look
from phonekit.portrait import screen

app = App(name="RN Notes", slug="rnnotes", version="0.1", author="FruitBasket", description="A React Native notebook",
          glyph="APP_ICON_AI_ASSISTANT_SMALL", header=False, **look.app_args())
screen(app, high_resolution=True)
app.main()
"""


def near(pixel, want, tolerance=48):
    return all(abs(a - b) <= tolerance for a, b in zip(pixel, want))


def hd_app():
    """A scratch copy of the app whose layout uses the 384 x 640 pictures."""
    app = OUT / "hd-app"
    app.mkdir(parents=True, exist_ok=True)
    (app / "Makefile").write_text(f"APP := rnnotes\ninclude {SDK / 'react-native' / 'app.mk'}\n")
    (app / "layout.py").write_text(HD_LAYOUT)
    return app


def build(mode):
    folder = OUT / mode
    app, flags = HERE, []
    if mode == "hd":
        app = hd_app()
    elif mode == "native":
        flags = ["RN_NATIVE=1"]
    subprocess.run(["make", "-C", str(app), f"ENTRY={HERE / 'ResolutionTrial.jsx'}", f"B={folder}", *flags,
                    str(folder / "rn-test")], check=True, stdout=subprocess.DEVNULL)
    run = folder / "run"
    (run / "build").mkdir(parents=True, exist_ok=True)
    subprocess.run([str(folder / "rn-test")], cwd=run, check=True)  # writes run/build/<key>.bc7
    frames = {}
    for key in ("open", "down", "right", "left"):
        raw = (run / "build" / f"{key}.bc7").read_bytes()
        frames[key] = decode_frame(raw).convert("RGB")
        frames[key].save(run / "build" / f"{key}.png")
    return frames, run / "build"


def check(mode):
    frames, where = build(mode)
    errors = []
    if frames["open"].size != SIZE[mode]:
        errors.append(f"frame is {frames['open'].size}, expected {SIZE[mode]}")
    if frames["open"].tobytes() != frames["down"].tobytes():
        errors.append("frame A changed while idle (open vs down)")
    if frames["right"].tobytes() != frames["left"].tobytes():
        errors.append("frame B changed while idle (right vs left)")
    sx, sy = frames["open"].width / 256, frames["open"].height / 512  # output pixels per layout unit
    for letter, image in (("A", frames["open"]), ("B", frames["right"])):
        for i in range(8):
            x, y = i % 2 * 128, i // 2 * 128
            # marker: its left padding (layout 4..8 across, 4..18 down); corner: the middle of the 8 x 8 square
            for name, (u, v) in (("marker", (6, 8)), ("corner", (124, 124))):
                pixel = image.getpixel((int((x + u) * sx), int((y + v) * sy)))
                if not near(pixel, MARK[letter]):
                    errors.append(f"{letter}{i + 1} {name} is {pixel}")
    for i in range(8):
        x, y = i % 2 * 128, i // 2 * 128
        box = (round(x * sx), round(y * sy), round((x + 128) * sx), round((y + 128) * sy))
        if frames["open"].crop(box).tobytes() == frames["right"].crop(box).tobytes():
            errors.append(f"cell {i + 1} is the same in A and B")
    ab = Image.new("RGB", (frames["open"].width * 2 + 8, frames["open"].height), (60, 60, 60))
    ab.paste(frames["open"], (0, 0))
    ab.paste(frames["right"], (frames["open"].width + 8, 0))
    ab.save(OUT / mode / "ab.png")
    print(f"{mode}: {frames['open'].size[0]} x {frames['open'].size[1]}, {where}, {OUT / mode / 'ab.png'}")
    return frames, [f"{mode}: {e}" for e in errors]


def compare(hd, native):
    """hd | native at the phone panel's size, same filter, same framing."""
    folder = OUT / "compare"
    folder.mkdir(parents=True, exist_ok=True)
    notes = []
    for letter, key in (("A", "open"), ("B", "right")):
        left = hd[key].resize(PANEL, Image.BILINEAR)
        right = native[key].resize(PANEL, Image.BILINEAR)
        gap, label = 16, 28
        sheet = Image.new("RGB", (PANEL[0] * 2 + gap, PANEL[1] + label), (40, 40, 40))
        draw = ImageDraw.Draw(sheet)
        draw.text((8, 8), f"HD 384 x 640 (current), frame {letter}", fill=(255, 255, 255))
        draw.text((PANEL[0] + gap + 8, 8), f"native 512 x 1024, frame {letter}", fill=(255, 255, 255))
        sheet.paste(left, (0, label))
        sheet.paste(right, (PANEL[0] + gap, label))
        sheet.save(folder / f"{letter}.png")
        # top two rows of cells (layout y 0..256), 2x nearest so single pixels stay visible
        crop = sheet.crop((0, label, sheet.width, label + PANEL[1] // 2))
        crop.resize((crop.width * 2, crop.height * 2), Image.NEAREST).save(folder / f"{letter}-crop.png")
        diff = ImageStat.Stat(ImageChops.difference(left, right).convert("L")).mean[0]
        notes.append(f"frame {letter}: mean difference hd vs native at {PANEL[0]} x {PANEL[1]} is {diff:.2f} of 255")
        print(f"compare {letter}: {folder / f'{letter}.png'}, {folder / f'{letter}-crop.png'}")
    if not all(float(n.split(" is ")[1].split()[0]) > 0 for n in notes):
        notes.append("hd and native look identical at panel size")
    return notes


results = {mode: check(mode) for mode in ("default", "hd", "native")}
errors = [e for _, errs in results.values() for e in errs]
for note in compare(results["hd"][0], results["native"][0]):
    print(note)
for e in errors:
    print(e)
sys.exit(1 if errors else 0)
