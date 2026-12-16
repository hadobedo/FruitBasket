"""Owned portrait presenter (sdk/react-native/owned.h) on the desktop SDK: builds a real
phonekit.portrait.screen(app, owned=True) layout, the supersampled paint assets, sdk/desktop/phone.c and
tests/owned_present_test.cpp (encodeNative + encodeHD of one paint), runs it, and checks the frames it saved with
decode_frame. App side only: nothing on the console fills fruitbasket_s0..7 yet.

Usage: python tests/owned_present_test.py [--cc cc] [--cxx c++] [--keep]
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'sdk' / 'layout'))
import numpy as np
from phonekit.portrait import OWNED_ALL, OWNED_SLOTS, decode_frame

LAYOUT = '''import sys
sys.path.insert(0, %r)
from phonekit import App, look
from phonekit.portrait import screen
app = App('RN Owned', 'rnowned', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, **look.app_args())
screen(app, owned=True)
app.main()
''' % str(ROOT / 'sdk' / 'layout')

CC, CXX, KEEP = 'cc', 'c++', False


class OwnedPresentTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scratch = os.environ.get('TMPDIR') or str(Path.home() / '.cache' / 'tmp')
        os.makedirs(scratch, exist_ok=True)
        cls.dir = Path(tempfile.mkdtemp(prefix='owned_present_', dir=scratch))
        cls.addClassCleanup(cls.cleanup)   # (runs even if the build below fails)
        b = cls.dir / 'build'
        (cls.dir / 'layout.py').write_text(LAYOUT)
        run = lambda *a, **kw: subprocess.run(a, check=True, capture_output=True, text=True, **kw)
        run(sys.executable, 'layout.py', str(b), cwd=cls.dir)
        run(sys.executable, str(ROOT / 'sdk' / 'react-native' / 'assets.py'), str(b), '--supersample')
        cls.header = (b / 'app_gen.h').read_text()
        inc = ['-I' + str(ROOT / 'sdk' / 'runtime'), '-I' + str(b), '-I' + str(ROOT / 'sdk' / 'desktop')]
        run(CC, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Wno-unused-parameter', *inc, '-DPHONE_LIVE_PAGE=0',
            '-c', str(ROOT / 'sdk' / 'desktop' / 'phone.c'), '-o', str(cls.dir / 'phone.o'))
        run(CXX, '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
            '-Wno-missing-field-initializers', *inc, '-I' + str(ROOT / 'sdk' / 'react-native'),
            str(ROOT / 'tests' / 'owned_present_test.cpp'), str(cls.dir / 'phone.o'), '-pthread',
            '-o', str(cls.dir / 'owned_present'))
        frames = cls.dir / 'frames'
        frames.mkdir()
        cls.result = subprocess.run([str(cls.dir / 'owned_present'), str(frames)], capture_output=True, text=True)
        cls.frames = frames

    @classmethod
    def cleanup(cls):
        if KEEP:
            print('kept', cls.dir, file=sys.stderr)
        else:
            shutil.rmtree(cls.dir, ignore_errors=True)

    def test_desktop_run(self):
        self.assertEqual(self.result.returncode, 0, self.result.stderr + self.result.stdout)
        self.assertIn('owned presenter:', self.result.stdout)

    def test_header_matches_layout(self):
        """owned.h's names and slots are the layout's (TXT_FRUITBASKET_S0..7 aren't contiguous: text 3 is the card's)."""
        src = (ROOT / 'sdk' / 'react-native' / 'owned.h').read_text()
        names = re.search(r'owned_name\[OWNED_N\] = \{(.*?)\};', src, re.S).group(1)
        self.assertEqual(tuple(re.findall(r'"([a-z0-9_]+)"', names)), OWNED_SLOTS)
        texts = re.search(r'owned_text\[OWNED_N\] = \{(.*?)\};', src, re.S).group(1)
        self.assertEqual(re.findall(r'TXT_\w+', texts), ['TXT_' + s.upper() for s in OWNED_SLOTS])
        self.assertIn('#define OWNED_ALL 0xFFu', src)
        self.assertEqual(OWNED_ALL, 0xFF)
        for s in OWNED_SLOTS:
            self.assertRegex(self.header, r'#define TXT_%s \d' % s.upper())
        self.assertRegex(self.header, r'#define INT_OWNED_READY \d')
        self.assertRegex(self.header, r'#define PIC_CANVAS 0\b')
        self.assertRegex(self.header, r'#define PIC_HD10 11\b')

    def test_one_paint_both_frames(self):
        """The saved frame A: encodeNative (512 x 1024) and encodeHD (384 x 640) of the same paint, read back with
        phonekit's own decode_frame."""
        native = (self.frames / 'a.native').read_bytes()
        hd = (self.frames / 'a.hd').read_bytes()
        self.assertEqual((len(native), len(hd)), (512 * 1024, 384 * 640))
        n = decode_frame(native)
        h = decode_frame(hd)
        self.assertEqual((n.size, h.size), ((512, 1024), (384, 640)))
        a = np.asarray(n.convert('RGB')).astype(int)
        # the paint: R = x / 2, G = y / 4, B = 0x40 (BC7 mode 6 keeps 7 bits plus a shared one)
        y, x = np.mgrid[0:1024, 0:512]
        self.assertLessEqual(np.abs(a[..., 0] - x // 2).max(), 2)
        self.assertLessEqual(np.abs(a[..., 1] - y // 4).max(), 2)
        from PIL import Image
        down = np.asarray(n.convert('RGB').resize((384, 640), Image.BOX)).astype(int)
        diff = np.abs(down - np.asarray(h.convert('RGB')).astype(int))
        self.assertLess(diff.mean(), 1.5)
        self.assertLessEqual(diff.max(), 6)

    def test_wire_order_assumed_by_the_check(self):
        """The fixture applies a tick's ints before its texts: client.c's send_values order (UDP, no ack per text).
        If this changes, owned.h's one-tick gap between a name and its bit needs another look."""
        src = (ROOT / 'sdk' / 'runtime' / 'client.c').read_text()
        body = src[src.index('static void send_values(int all)'):]
        body = body[:body.index('\nstatic void send_rows')]
        ints = min(body.index('g_commit.iv'), body.index('PH_INT'))
        self.assertLess(ints, body.index('PH_TEXT'))
        # a text set back to what the host last got isn't sent again: a name cleared and rewritten in one tick
        # never reaches the host as a change
        setter = src[src.index('void phone_text(int i, const char *s)'):]
        self.assertIn('if (!memcmp(b, g_tv[i], sizeof b)) return;', setter[:setter.index('\n}')])
        # everything is resent now and then, which is what repairs a lost datagram
        self.assertRegex(src, r't - tvals > 5\) \{ tvals = t; send_values\(1\)')


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--cc', default=CC)
    p.add_argument('--cxx', default=CXX)
    p.add_argument('--keep', action='store_true')
    args, rest = p.parse_known_args()
    CC, CXX, KEEP = args.cc, args.cxx, args.keep
    unittest.main(argv=[sys.argv[0]] + rest)
