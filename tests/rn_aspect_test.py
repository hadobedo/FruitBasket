"""RN_ASPECT (sdk/react-native/app.mk): one paint at page height 512 (default) and 455 (opt-in), through paint.h's
live 384 x 640 and owned 512 x 1024 encoders, decoded with phonekit's decode_frame and stretched to the 864 x 1536
phone screen like the layout does. Checks a circle and a line of text keep their shape on the phone only with the
opt-in, that both pictures stay full bleed and line up with each other, and that the default pictures don't move.

Usage: python tests/rn_aspect_test.py [--cxx c++] [--keep] [-v]
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'sdk' / 'layout'))
import numpy as np
from PIL import Image
from phonekit.portrait import decode_frame

PHONE = (864, 1536)
CXX, KEEP = 'c++', False


def bbox(mask):
    ys, xs = np.nonzero(mask)
    return int(xs.min()), int(ys.min()), int(xs.max() + 1), int(ys.max() + 1)


def shape(box):
    x0, y0, x1, y1 = box
    return (x1 - x0) / (y1 - y0)


class AspectTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scratch = os.environ.get('TMPDIR') or str(Path.home() / '.cache' / 'tmp')
        os.makedirs(scratch, exist_ok=True)
        cls.dir = Path(tempfile.mkdtemp(prefix='rn_aspect_', dir=scratch))
        cls.addClassCleanup(cls.cleanup)
        run = lambda *a: subprocess.run(a, check=True, capture_output=True, text=True)
        run(sys.executable, str(ROOT / 'sdk' / 'react-native' / 'assets.py'), str(cls.dir), '--supersample')
        cls.runs, cls.report = {}, []
        for height in (512, 455):
            out = cls.dir / str(height)
            out.mkdir()
            exe = cls.dir / f'aspect{height}'
            run(CXX, '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', f'-DPAGE_HEIGHT={height}',
                '-I' + str(cls.dir), '-I' + str(ROOT / 'sdk' / 'react-native'),
                str(ROOT / 'tests' / 'rn_aspect_test.cpp'), '-o', str(exe))
            run(str(exe), str(out))
            paint = np.frombuffer((out / 'paint.rgb').read_bytes(), '<u4').reshape(height * 2, 512)
            frames = {}
            for kind in ('hd', 'native'):
                raw = (out / f'{kind}.bc7').read_bytes()
                picture = decode_frame(raw).convert('RGB')
                frames[kind] = np.asarray(picture.resize(PHONE, Image.BILINEAR)).astype(int)
                frames[kind + '_raw'] = raw
            cls.runs[height] = paint, frames

    @classmethod
    def cleanup(cls):
        if KEEP:
            print('kept', cls.dir, file=sys.stderr)
        else:
            shutil.rmtree(cls.dir, ignore_errors=True)
        for line in cls.report:
            print(line, file=sys.stderr)

    @staticmethod
    def circle(a):
        return bbox((a[..., 0] > 160) & (a[..., 1] > 120) & (a[..., 2] < 100))

    @staticmethod
    def text(a, y0, y1):
        band = a[y0:y1]
        x0, t0, x1, t1 = bbox((band[..., 0] > 128) & (band[..., 1] > 128) & (band[..., 2] > 128))
        return int(x0), int(t0 + y0), int(x1), int(t1 + y0)

    def test_circle_and_text_shape(self):
        for height, want_round in ((512, False), (455, True)):
            paint, frames = self.runs[height]
            rgb = np.stack([(paint >> 16) & 255, (paint >> 8) & 255, paint & 255], -1)
            # text in the paint buffer is drawn at its own (square pixel) shape
            ptext = shape(self.text(rgb, 290 * 2, 340 * 2))
            for kind in ('hd', 'native'):
                a = frames[kind]
                c = shape(self.circle(a))
                y = 1536 / height
                t = shape(self.text(a, int(285 * y), int(345 * y))) / ptext
                self.report.append(f'page 256x{height} {kind:6}: circle w/h {c:.4f}, text stretch {t:.4f}')
                if want_round:
                    self.assertAlmostEqual(c, 1.0, delta=0.02)
                    self.assertAlmostEqual(t, 1.0, delta=0.03)
                else:   # the stretch the phone showed: 864/256 across, 1536/512 down
                    self.assertAlmostEqual(c, 1.125, delta=0.02)
                    self.assertAlmostEqual(t, 1.125, delta=0.03)

    def test_full_bleed(self):
        """The first and last page rows reach the top and bottom of the phone in both pictures, edge to edge."""
        for height in (512, 455):
            for kind in ('hd', 'native'):
                a = self.runs[height][1][kind]
                for row in (0, 1535):
                    red = (a[row, :, 0] > 150) & (a[row, :, 1] < 60)
                    self.assertTrue(red.all(), (height, kind, row))
                self.assertFalse(((a[768, :, 0] > 150) & (a[768, :, 1] < 60)).any())

    def test_live_and_owned_line_up(self):
        """Switching between the live pictures and the owned squares mustn't move anything."""
        for height in (512, 455):
            frames = self.runs[height][1]
            hd, native = frames['hd'], frames['native']
            ch, cn = self.circle(hd), self.circle(native)
            self.report.append(f'page 256x{height} circle on phone: live {ch}, owned {cn}')
            self.assertLessEqual(max(abs(p - q) for p, q in zip(ch, cn)), 3)
            y = 1536 / height
            th, tn = self.text(hd, int(285 * y), int(345 * y)), self.text(native, int(285 * y), int(345 * y))
            self.assertLessEqual(max(abs(p - q) for p, q in zip(th, tn)), 3)
            self.assertLess(np.abs(hd - native).mean(), 3)

    def test_same_pictures(self):
        """Same picture sizes either way: only the page inside changes."""
        for height in (512, 455):
            frames = self.runs[height][1]
            self.assertEqual((len(frames['hd_raw']), len(frames['native_raw'])), (384 * 640, 512 * 1024))


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--cxx', default=CXX)
    p.add_argument('--keep', action='store_true')
    args, rest = p.parse_known_args()
    CXX, KEEP = args.cxx, args.keep
    unittest.main(argv=[sys.argv[0]] + rest)
