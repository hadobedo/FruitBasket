"""Experimental owned portrait layout (phonekit.portrait.screen(app, owned=True)): eight late-bound 256 squares at
512 x 1024 over the 384 x 640 fallback. Desktop SDK only: builds real phonekit screens and reads the rbf back."""
import collections
import contextlib
import io
import os
import re
import struct
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'sdk' / 'layout'))
import numpy as np
from phonekit import App, framework, look, picture, ui
from phonekit.app import MAX_BINDINGS
from phonekit.game import attr, find, joaat, kid, kids, named, text
from phonekit.portrait import OWNED_ALL, OWNED_SIZE, OWNED_SLOTS, decode_frame, owned_tiles, screen
from phonekit.rbftree import parse

ROOT = Path(__file__).resolve().parents[1]


def setups(node):
    """[(member, path)] of every link request under node."""
    out = []
    for item in find(node if isinstance(node[0], list) else [node], lambda n: n[1] == 'Item' and any(c[1] == 'BindingSetup' for c in n[3] if c[0] == 'S')):
        out.append((text(kid(kid(item, 'MemberPath'), 'Path')), text(kid(kid(item, 'BindingSetup'), 'Path'))))
    return out


def dictionary(item):
    """{key: value} and default of the int dictionary conversion on a link request item."""
    conv = kid(item, 'Converter')
    table = {int(attr(e, 'key')): int.from_bytes(e[3][1][3], 'little', signed=True) for e in kids(kid(conv, 'Dictionary'), 'Item')}
    dflt = next((int.from_bytes(c[3], 'little', signed=True) for c in conv[3] if c[0] == 'A' and c[1] == 'Default'), None)
    return table, dflt


def lp_of(node):
    lp = kid(node, 'LayoutParams')
    return {c[1]: c[3] for c in lp[3] if c[0] == 'A'}


class OwnedPortraitTest(unittest.TestCase):
    def setUp(self):
        for registry in (ui.EVENTS, ui.LINKS, ui.EXT, ui.ROWS, ui.PAGE_MAP):
            registry.clear()
            self.addCleanup(registry.clear)
        scratch = os.environ.get('TMPDIR') or str(Path.home() / '.cache' / 'tmp')
        self.out = Path(self.enterContext(tempfile.TemporaryDirectory(dir=scratch)))
        argv = sys.argv[:]
        sys.argv[:] = ['layout.py', str(self.out)]   # (screen() puts blank.png under argv[1])
        self.addCleanup(sys.argv.__setitem__, slice(None), argv)
        self.log = io.StringIO()
        self.enterContext(contextlib.redirect_stdout(self.log))

    def app(self, **kw):
        return App('RN Notes', 'rnnotes', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, **look.app_args(), **kw)

    def build(self, app):
        app.build(str(self.out))
        _, tree = parse((self.out / 'rbf' / 'screen.rbf').read_bytes())
        header = (self.out / 'app_gen.h').read_text()
        return tree, header

    def owned_build(self, **kw):
        app = self.app(**kw)
        screen(app, owned=True)
        tree, header = self.build(app)
        macro = lambda s: int(header.split('#define %s ' % s, 1)[1].split()[0])
        texts = [ui._text_path(macro('TXT_' + s.upper())) for s in OWNED_SLOTS]
        ready = ui._int_path(macro('INT_OWNED_READY'))
        return app, tree, texts, ready

    def test_owned_images_fill_and_tile_the_box(self):
        _, tree, _, _ = self.owned_build()
        cover = np.zeros((1536, 864), np.uint8)
        for i in range(len(OWNED_SLOTS)):
            im = named(tree, 'IMG_Owned%d' % i)
            sp = kid(im, 'SpecializedLayoutParams')
            self.assertEqual([text(c) for c in sp[3] if c[0] == 'S' and c[1] == 'Stretch'], ['FILL'])
            a = lp_of(im)
            f = lambda k: int(struct.unpack('<d', a[k])[0]) if k in a else 0
            l, t, w, h = f('leftMargin'), f('topMargin'), f('width'), f('height')
            self.assertLessEqual(l + w, 864); self.assertLessEqual(t + h, 1536)
            cover[t:t + h, l:l + w] += 1
        self.assertEqual(int(cover.min()), 1)   # no gaps
        self.assertLessEqual(int(cover.max()), 4)
        self.assertEqual(int((cover > 1).sum()), 2 * 1536 + 3 * 2 * 864 - 3 * 2 * 2)   # only the 2-px internal seams

    def test_names_fit_and_collide_with_nothing_known(self):
        self.assertEqual(OWNED_SLOTS, tuple('fruitbasket_s%d' % i for i in range(8)))
        for n in OWNED_SLOTS:
            # owntex.c ot_area name[16]: 15 chars + NUL
            self.assertRegex(n, r'^[a-z0-9_]{1,15}$')
        self.assertEqual(len({picture.key(n) for n in OWNED_SLOTS}), 8)
        self.assertEqual(len({joaat(n) for n in OWNED_SLOTS}), 8)
        self.assertTrue(all(picture.key(n) not in (0, (1 << 64) - 1) and joaat(n) != 0 for n in OWNED_SLOTS))
        # the gallery name scheme owntex.asm's ABI check is built on
        asm = (ROOT / 'sdk' / 'runtime' / 'owntex.asm').read_text()
        self.assertIn('0x%016x' % picture.key('gallery_app_0'), asm)
        self.assertIn('0x%08x' % joaat('gallery_app_0'), asm)
        probe = re.findall(r'"([a-z0-9_]+)"', (ROOT / 'sdk' / 'runtime' / 'texprobe.h').read_text())
        self.assertTrue(probe)
        known = {
            'home icon placeholder': [ui.HOME_ICON],
            'home icons': framework.ICON_NAMES,
            'home icons (16, 0.3.0 plan)': ['fruitbasket_%02d' % (i + 1) for i in range(16)],
            'POOL': list(picture.POOL), 'ICONS': list(picture.ICONS.values()),
            'SHARED': list(picture.SHARED.values()),
            'RESERVED': [t for v in picture.RESERVED.values() for t in v],
            'GLYPHS': framework.GLYPHS, 'texprobe': probe,
            'gallery': ['gallery_app_%d' % i for i in range(1024)],
        }
        keys = {picture.key(m) for ms in known.values() for m in ms}
        members = {joaat(m) for ms in known.values() for m in ms}
        for n in OWNED_SLOTS:
            for group, ms in known.items():
                self.assertNotIn(n, ms, group)
            self.assertNotIn(picture.key(n), keys, n)
            self.assertNotIn(joaat(n), members, n)

    def test_eight_tile_frame_round_trip(self):
        """Synthetic mode-6 tiles, one solid block per 4 x 4, colored by (slot, block x, block y): decode_frame puts
        slot i's 65536 bytes exactly at owned_tiles()[i]."""
        order = picture.tile_order(64, 64)

        def block(r, g, b):   # c0 == c1, p = 0: every index decodes to (2c, ...)
            v = 1 << 6
            for bit, c in zip(range(7, 63, 14), (r // 2, g // 2, b // 2, 127)):
                v |= c << bit | c << (bit + 7)
            return v.to_bytes(16, 'little')

        raw = bytearray()
        for i in range(8):
            tile = bytearray(65536)
            for by in range(64):
                for bx in range(64):
                    o = order[by * 64 + bx] * 16
                    tile[o:o + 16] = block(i * 32, bx * 4, by * 4)
            raw += tile
        got = np.asarray(decode_frame(bytes(raw)).convert('RGB'))
        self.assertEqual(got.shape, (1024, 512, 3))
        # expected from the geometry alone: 2 squares across, rows from the top
        Y, X = np.mgrid[0:1024, 0:512]
        want = np.stack([((Y // 256) * 2 + X // 256) * 32, (X % 256) // 4 * 4, (Y % 256) // 4 * 4], -1).astype(np.uint8)
        self.assertTrue(np.array_equal(got, want))
        for i, (x, y, e) in enumerate(owned_tiles()):
            self.assertEqual(int(got[y, x, 0]), i * 32)
            self.assertEqual(int(got[y + e - 1, x + e - 1, 0]), i * 32)

    def test_default_screens_have_no_owned_parts(self):
        for hr in (False, True):
            with self.subTest(high_resolution=hr):
                for r in (ui.EVENTS, ui.LINKS, ui.EXT, ui.ROWS, ui.PAGE_MAP): r.clear()
                app = self.app()
                screen(app, high_resolution=hr)
                tree, header = self.build(app)
                self.assertNotIn('FRUITBASKET_S', header)
                self.assertNotIn('OWNED', header)
                self.assertFalse(find(tree, lambda n: n[1] == 'Name' and text(n).startswith(('IMG_Owned', 'PANEL_PortraitOwned', 'PANEL_PortraitFallback'))))
                self.assertFalse(any(m in ('Texture', 'TextureDictionary') for m, _ in setups(tree)))
                self.assertEqual(len(app.pictures), 12 if hr else 5)

    def test_layout_builds_and_matches_frame_order(self):
        app, tree, texts, ready = self.owned_build()
        self.assertEqual(OWNED_SIZE, (512, 1024))
        tiles = list(owned_tiles())
        self.assertEqual(len(tiles), len(OWNED_SLOTS))
        # the same squares, in the same order, decode_frame takes from a 512 x 1024 frame
        self.assertEqual(sum(e * e for _, _, e in tiles), 512 * 1024)
        top = named(tree, 'PANEL_Portrait')
        self.assertEqual([text(kid(c, 'Name')) for c in kids(kid(top, 'Children'), 'Item')], ['PANEL_PortraitFallback', 'PANEL_PortraitOwned'])
        for i, (x, y, e) in enumerate(tiles):
            a = lp_of(named(tree, 'IMG_Owned%d' % i))
            f = lambda k: struct.unpack('<d', a[k])[0] if k in a else 0.0
            self.assertEqual((f('leftMargin'), f('topMargin')), (round(x * 864 / 512), round(y * 1536 / 1024)))
            self.assertEqual(f('width'), 432 + (2 if x == 0 else 0))
            self.assertEqual(f('height'), 384 + (2 if y < 768 else 0))
        # desktop: an RN_NATIVE frame still decodes to the owned size
        self.assertEqual(decode_frame((b'\x40' + bytes(15)) * (512 * 1024 // 16)).size, OWNED_SIZE)

    def test_fallback_until_all_ready(self):
        _, tree, texts, ready = self.owned_build()
        fb = named(tree, 'PANEL_PortraitFallback')
        vis = [it for it in kids(kid(kid(fb, 'BindingSet'), 'LinkRequests'), 'Item')]
        self.assertEqual(len(vis), 1)
        self.assertEqual(text(kid(kid(vis[0], 'MemberPath'), 'Path')), 'Visible')
        self.assertEqual(text(kid(kid(vis[0], 'BindingSetup'), 'Path')), ready)
        conv = kid(vis[0], 'Converter')
        self.assertEqual(text(kid(conv, 'Operator')), 'NOT_EQUAL')
        self.assertEqual(int.from_bytes(next(c for c in kid(conv, 'TargetValue')[3] if c[1] == 'value')[3], 'little'), OWNED_ALL)
        self.assertEqual(OWNED_ALL, 0xFF)
        # the fallback keeps every portrait_hd square, and nothing in it is late-bound
        self.assertEqual(len(find([fb], lambda n: n[1] == 'Name' and text(n).startswith('IMG_HD'))), 12)
        self.assertFalse(any(m in ('Texture', 'TextureDictionary') for m, _ in setups(fb)))
        for i in range(8):
            im = named(tree, 'IMG_Owned%d' % i)
            # starts transparent; any mask short of all eight keeps it so (and the fallback shown)
            self.assertEqual(int.from_bytes(next(c for c in im[3] if c[0] == 'A' and c[1] == 'Alpha')[3], 'little'), 0)
            alpha = next(it for it in kids(kid(kid(im, 'BindingSet'), 'LinkRequests'), 'Item')
                         if text(kid(kid(it, 'MemberPath'), 'Path')) == 'Alpha')
            self.assertEqual(text(kid(kid(alpha, 'BindingSetup'), 'Path')), ready)
            self.assertEqual(dictionary(alpha), ({OWNED_ALL: 100}, 0))
        for mask in (0, 1, 0x7F, 0xFE, OWNED_ALL):
            owned_shown = dictionary(alpha)[0].get(mask, dictionary(alpha)[1]) == 100
            self.assertEqual(owned_shown, mask == OWNED_ALL)
            self.assertEqual(not owned_shown, mask != OWNED_ALL)   # (the fallback's NOT_EQUAL)
        # no owned image sits in a hidden-at-start panel (it would stay blank when shown)
        owned = named(tree, 'PANEL_PortraitOwned')
        self.assertNotIn('Visible', [m for m, _ in setups(owned)])
        self.assertFalse(find([owned], lambda n: n[1] == 'Visible') + [c for c in owned[3] if c[1] == 'Visible'])

    def test_slot_isolation(self):
        app, tree, texts, ready = self.owned_build()
        self.assertEqual(len(set(texts)), 8)
        self.assertNotIn(ready, texts)
        for i, slot in enumerate(OWNED_SLOTS):
            self.assertEqual(slot, 'fruitbasket_s%d' % i)
            self.assertEqual(len(slot), len(ui.HOME_ICON))   # (the owned dictionary name pattern)
            self.assertNotIn(slot, picture.POOL)
            self.assertNotEqual(slot, ui.HOME_ICON)
            im = named(tree, 'IMG_Owned%d' % i)
            links = dict((m, p) for m, p in setups(im) if m in ('Texture', 'TextureDictionary'))
            self.assertEqual(links, {'Texture': texts[i], 'TextureDictionary': texts[i]})
            # nothing static: no fixed texture, no borrowed tile id
            self.assertFalse([c for c in im[3] if c[0] == 'S' and c[1] in ('Texture', 'TextureDictionary', 'TiledTextureId')])
        # each name text is read by its own image only
        everywhere = collections.Counter(p for _, p in setups(tree))
        for t in texts:
            self.assertEqual(everywhere[t], 2)
        # the owned slots take no borrowed textures: the fallback's pictures are portrait_hd's, unchanged
        hd = self.app(); screen(hd, high_resolution=True); hd.build(str(self.out / 'hd'))
        self.assertEqual(app.pictures, hd.pictures)
        self.assertEqual(sorted(app.pic_slots), sorted(hd.pic_slots))

    def test_binding_limits(self):
        app, tree, texts, ready = self.owned_build()
        counts = collections.Counter(p for _, p in setups(tree) if '.' in p)
        self.assertEqual(counts[ready], 9)   # 8 alphas + the fallback's Visible
        self.assertLessEqual(max(counts.values()), MAX_BINDINGS)
        self.assertIn('screen bindings:', self.log.getvalue())
        self.assertIn('INT_OWNED_READY', (self.out / 'app_gen.h').read_text())
        # 8 texts: 0..2 and 4..8 (3 is the card's, absent here); texts >= 6 need a 0.2 host
        self.assertIn('needs FruitBasket', self.log.getvalue())
        self.assertIn('text 6', self.log.getvalue())

    def test_text_slots_run_out(self):
        # a non-card app has 9 texts: reserve two and the eight owned names no longer fit
        app = self.app()
        app.reserve_text(0, 1)
        screen(app, owned=True)
        with self.assertRaisesRegex(ValueError, 'no free text slots for TXT_FRUITBASKET_S'):
            app.build(str(self.out))
        # one spare fits
        for r in (ui.EVENTS, ui.LINKS, ui.EXT, ui.ROWS, ui.PAGE_MAP): r.clear()
        app = self.app()
        app.reserve_text(0)
        screen(app, owned=True)
        app.build(str(self.out))


if __name__ == '__main__':
    unittest.main()
