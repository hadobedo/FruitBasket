"""Build an alpha atlas for Tabler components imported by a React Native app."""

import io
import json
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image

source, package, output = map(Path, sys.argv[1:])
names = sorted(
    set(re.findall(r"@tabler/icons-react-native/(Icon\w+)", source.read_text()))
)
with output.open("w") as out:
    print("static const unsigned char icons[][24*24] = {", file=out)
    for name in names:
        stem = name.removeprefix("Icon")
        variant = "filled" if stem.endswith("Filled") else "outline"
        slug = re.sub(r"(?<!^)([A-Z0-9])", r"-\1", stem.removesuffix("Filled")).lower()
        svg = package / "icons" / variant / (slug + ".svg")
        png = subprocess.check_output(["rsvg-convert", "-w", "24", str(svg)])
        alpha = Image.open(io.BytesIO(png)).convert("RGBA").getchannel("A")
        print("{" + ",".join(map(str, alpha.tobytes())) + "},", file=out)
    print("};", file=out)
output.with_suffix(".json").write_text(json.dumps(names))
