"""A portrait BC7 surface. Register before other pictures for live slot zero."""

from .ui import LP, image, panel
from . import ui

# Experimental (desktop prototype): eight owned 256 squares, 512 x 1024, painted by the host into texture
# dictionaries of these names (the fruitbasket_xx pattern). Fallback: portrait_hd until all eight are in.
OWNED_SLOTS = tuple('fruitbasket_s%d' % i for i in range(8))
OWNED_SIZE = (512, 1024)
OWNED_ALL = (1 << len(OWNED_SLOTS)) - 1   # the ready int: bit i set once slot i's dictionary exists


def portrait(app, blank):
    # Use a single origin. A scroll viewer offsets a nested horizontal stack
    # relative to a centered image, splitting lines at the middle of the phone.
    # Stretch all five textures equally so the full 256 x 512 surface fits.
    app.fullscreen_page = app.current_page
    w, h = 432, 384
    source = str(blank.resolve())
    top = app.picture(source, 256, slot='canvas')
    images = [image('IMG_Canvas', top, LP(2*w, 2*h, ha='HALIGN_LEFT'), fill=True)]
    for i in range(4):
        tile = app.picture(source, 128, slot=f'tile{i}')
        offset = ((i % 2)*w, (2 + i//2)*h, 0, 0)
        images.append(image(f'IMG_Tile{i}', tile, LP(w, h, ha='HALIGN_LEFT', m=offset), fill=True))
    return panel('PANEL_Portrait', images, LP(2*w, 4*h, ha='HALIGN_CENTER'))


def hd_tiles():
    """Output rectangles in picture slot order, in pixels."""
    yield 0, 0, 256
    for y in range(0, 640, 128):
        for x in range(0, 384, 128):
            if x >= 256 or y >= 256:
                yield x, y, 128


def decode_frame(raw):
    """Decode a standalone React Native desktop frame in any of its formats."""
    from PIL import Image
    from .picture import decode_bc7_mode6

    if len(raw) == 512 * 1024:
        # Desktop-only RN_NATIVE: eight 256 squares, rows from the top.
        size = (512, 1024)
        tiles = [(x, y, 256) for y in range(0, 1024, 256) for x in (0, 256)]
    elif len(raw) == 384 * 640:
        size, tiles = (384, 640), hd_tiles()
    elif len(raw) == 256 * 512:
        size, tiles = (256, 512), [(0, 0, 256), (0, 256, 256)]
    else:
        raise ValueError(f'Unexpected portrait frame length {len(raw)}')
    image = Image.new('RGB', size)
    start = 0
    for x, y, edge in tiles:
        end = start + edge * edge
        rgba = decode_bc7_mode6(raw[start:end], edge // 4, edge // 4)
        image.paste(Image.fromarray(rgba), (x, y))
        start = end
    return image


def portrait_hd(app, blank):
    app.fullscreen_page = app.current_page
    images = []
    for i, (x, y, size) in enumerate(hd_tiles()):
        slot = 'canvas' if not i else f'hd{i-1}'
        pic = app.picture(str(blank.resolve()), size, slot=slot)
        # Round shared edges once. 1536 isn't divisible by five.
        top = round(y * 1536 / 640)
        height = round((y + size) * 1536 / 640) - top
        # Overlap internal edges to cover the game's dark sampling fringe.
        width = size * 864 // 384 + (2 if x + size < 384 else 0)
        height += 2 if y + size < 640 else 0
        lp = LP(width, height, ha='HALIGN_LEFT',
                m=(x * 864 // 384, top, 0, 0))
        images.append(image(f'IMG_HD{i}', pic, lp, fill=True))
    return panel('PANEL_Portrait', images, LP(864, 1536, ha='HALIGN_CENTER'))


def owned_tiles():
    """Owned rectangles in slot order, in pixels: decode_frame's 512 x 1024 order (rows from the top)."""
    for y in range(0, OWNED_SIZE[1], 256):
        for x in (0, 256):
            yield x, y, 256


def owned_image(i, name, ready, lp):
    """Owned slot i, late-bound like framework._pg_tile: Texture and TextureDictionary come from text `name` (an image
    whose texture didn't exist when it was made stays blank; a newly written name is looked up), hidden on alpha
    until the ready int is OWNED_ALL (an image in a panel that starts hidden stays blank when shown)."""
    import struct
    im = ui.ITEM('UIImage', lp, ui._typed('SpecializedLayoutParams', 'rage__fwuiStretchParams', ui.V('Stretch', 'FILL')),
                 ui.V('Name', 'IMG_Owned%d' % i), ['A', 'Alpha', 0x10, struct.pack('<q', 0)])
    b = ui.bind_alpha(ready, {OWNED_ALL: 100}, default=0); lr = ui.kid(b, 'LinkRequests')
    lr[3].append(ui._link('Texture', name)); lr[3].append(ui._link('TextureDictionary', name))
    im[3].append(b)
    return im


def portrait_owned(app, blank, names, ready):
    """portrait_hd as the fallback (shown while any slot is missing), the eight owned squares in front of it."""
    assert len(names) == len(OWNED_SLOTS)
    fallback = portrait_hd(app, blank)
    ui.set_text(ui.kid(fallback, 'Name'), 'PANEL_PortraitFallback')
    # (after its type and LayoutParams, where panel(binding=) puts it; it starts shown, so Visible is safe here)
    fallback[3].insert(2, ui.bind_if('Visible', ready, OWNED_ALL, op='NOT_EQUAL'))
    sx, sy = 864 / OWNED_SIZE[0], 1536 / OWNED_SIZE[1]
    images = []
    for i, (x, y, size) in enumerate(owned_tiles()):
        # overlap internal edges by 2, as portrait_hd
        width = round(size * sx) + (2 if x + size < OWNED_SIZE[0] else 0)
        height = round(size * sy) + (2 if y + size < OWNED_SIZE[1] else 0)
        lp = LP(width, height, ha='HALIGN_LEFT', m=(round(x * sx), round(y * sy), 0, 0))
        images.append(owned_image(i, names[i], ready, lp))
    owned = panel('PANEL_PortraitOwned', images, LP(864, 1536, ha='HALIGN_LEFT'))
    return panel('PANEL_Portrait', [fallback, owned], LP(864, 1536, ha='HALIGN_CENTER'))


def screen(app, *, high_resolution=False, owned=False, circle=False):
    """Open a React Native app directly on its live page.

    circle=True (opt-in): Circle goes back a step inside the app while its JS sets `circleBack = true`, and leaves the
    app as usual everywhere else (App.circle_int, sdk/react-native/circle.h). Without it Circle always leaves.

    owned=True (experimental): the 512 x 1024 owned layout over the 384 x 640 fallback. Declares named slots
    TXT_FRUITBASKET_S0..S7 (app.c writes OWNED_SLOTS[i] into each once that dictionary exists) and INT_OWNED_READY
    (a bit per slot; the owned squares replace the fallback only at OWNED_ALL)."""
    from pathlib import Path
    import sys
    from PIL import Image

    if circle:
        app.circle_int()
    if owned:
        names = [app.text(slot) for slot in OWNED_SLOTS]
        ready = app.int('owned_ready', max=OWNED_ALL)

    @app.screen
    def viewport():
        blank = Path(sys.argv[1] if len(sys.argv) > 1 else 'build') / 'blank.png'
        blank.parent.mkdir(exist_ok=True, parents=True)
        if not blank.exists():
            Image.new('RGB', (256, 256), '#10182a').save(blank)
        if owned:
            return portrait_owned(app, blank, names, ready)
        return portrait_hd(app, blank) if high_resolution else portrait(app, blank)


def _blank():
    from pathlib import Path
    import sys
    from PIL import Image
    blank = Path(sys.argv[1] if len(sys.argv) > 1 else 'build') / 'blank.png'
    blank.parent.mkdir(exist_ok=True, parents=True)
    if not blank.exists():
        Image.new('RGB', (256, 256), '#10182a').save(blank)
    return blank


def page(app, n, *, high_resolution=False):
    """React Native on page n of a C app (its Makefile sets RN_PAGE to the page's index and includes
    sdk/react-native/app.mk; app.c hands its entry points on, sdk/react-native/embed.h). Call it before building the
    other pages: it takes picture slot 0 (the live picture) now. The app needs App(header=False) and no credits or
    footer, so nothing on the page can take the game's selector: the controller goes to the JS there."""
    blank = _blank()
    app.picture(str(blank.resolve()), 256, slot='canvas')   # (portrait()'s first picture: the same slot)
    assert app.pic_slots['canvas'] == 0, 'portrait.page: call it before the app adds any picture'
    assert not app.header and not app.footer_items and not app.credits, 'portrait.page needs App(header=False), no footer or credits'

    @app.page(n)
    def viewport():
        return portrait_hd(app, blank) if high_resolution else portrait(app, blank)
    return viewport
