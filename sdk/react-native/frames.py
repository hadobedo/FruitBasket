"""Decode a desktop RN run into phone-sized PNGs."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "layout"))
from phonekit.portrait import decode_frame

for key in ("open", "down", "right", "left"):
    path = Path("build", key + ".bc7")
    decode_frame(path.read_bytes()).save(path.with_suffix(".png"))
