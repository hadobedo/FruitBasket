from pathlib import Path
import sys
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'layout'))
from phonekit.picture import tile_order

scale = 2 if '--supersample' in sys.argv else 1
out = Path(sys.argv[1])
out.mkdir(exist_ok=True, parents=True)
Image.new('RGB', (256, 256), '#10182a').save(out / 'blank.png')
with (out / 'assets.h').open('w') as f:
    print('#define RN_SCALE', scale, file=f)
    def array(kind, name, data):
        print('static const', kind, name + '[] = {' + ','.join(map(str, data)) + '};', file=f)
    array('unsigned short', 'tile', tile_order(64, 64))
    array('unsigned short', 'tile128', tile_order(32, 32))
    pixels, offsets, widths = bytearray(), [], []
    bearings, spans = [], []
    for weight in ('', '-Bold'):
        for size in range(10, 29):
            font = ImageFont.truetype('DejaVuSans' + weight + '.ttf', size * scale)
            for code in range(32, 127):
                width = round(font.getlength(chr(code)))
                left, _, right, _ = font.getbbox(chr(code))
                bearings.append(left)
                spans.append(right - left)
                image = Image.new('L', (right - left, (size + 5) * scale))
                ImageDraw.Draw(image).text((-left, 0), chr(code), font=font, fill=255)
                offsets.append(len(pixels))
                widths.append(width)
                pixels.extend(image.tobytes())
    array('signed char', 'bearings', bearings)
    array('unsigned char', 'spans', spans)
    array('unsigned', 'offsets', offsets)
    array('unsigned char', 'widths', widths)
    array('unsigned char', 'glyphs', pixels)
