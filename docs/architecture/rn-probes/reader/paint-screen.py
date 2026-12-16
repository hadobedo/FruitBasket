"""Decode a test frame without launching a server or touching the PS5."""
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "sdk/layout"))
from phonekit.picture import decode_bc7_mode6

path = Path(sys.argv[1])
raw = path.read_bytes()
assert len(raw) == 131072
image = Image.new("RGB", (256, 512))
for y in (0, 256):
    block = raw[y * 256 : y * 256 + 65536]
    image.paste(Image.fromarray(decode_bc7_mode6(block, 64, 64)), (0, y))
assert any(lo != hi for lo, hi in image.getextrema()), "Empty frame"
image.save(path.with_suffix(".png"))
