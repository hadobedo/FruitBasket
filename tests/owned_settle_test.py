"""Settle-then-snapshot (sdk/react-native/settle.h, opt-in RN_SETTLE) on the desktop SDK: the real
sdk/react-native/client.c, owned.h and sdk/desktop/phone.c, with a provider TIMING MODEL (owned_settle_provider.c;
nothing on the console fills fruitbasket_s0..7 yet). tests/owned_settle_test.cpp drives it and checks every tick.

- fixture runtime (always): rn_render paints three 512 x 1024 frames. Set OWNED_SETTLE_FIXTURES to a folder with
  threads.bc7, messages.bc7 and pairing.bc7 (T3 desktop captures) to use those; otherwise made-up frames.
- real React Native (only with $TMPDIR/rnps5 built, or RNPS5=...): the same driver inside runtime.cpp with Hermes and
  examples/rnnotes. Input only (the example has no timers). Skip it with --no-real.
Also checks that a normal build (no RN_SETTLE) compiles none of it.

Usage: python tests/owned_settle_test.py [--keep] [--no-real]
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RN = ROOT / 'sdk' / 'react-native'
KEEP, REAL = False, True
SCRATCH = os.environ.get('TMPDIR') or str(Path.home() / '.cache' / 'tmp')
RNPS5 = Path(os.environ.get('RNPS5') or Path(SCRATCH) / 'rnps5')
LAYOUT = '''import sys
sys.path.insert(0, %r)
from phonekit import App, look
from phonekit.portrait import screen
app = App('RN Settle', 'rnsettle', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, **look.app_args())
screen(app, owned=True)
app.main()
''' % str(ROOT / 'sdk' / 'layout')
DEFS = ['-DPHONE_LIVE_PAGE=0', '-DPHONE_LIVE_PAD=1', '-DPHONE_LIVE_TILES=1', '-DPHONE_JOB_STACK_BYTES=2097152']
WARN = ['-Wall', '-Wextra', '-Wno-unused-parameter', '-Werror']
PROVIDER = '-DRN_SETTLE_PROVIDER="%s"' % (ROOT / 'tests' / 'owned_settle_provider.h')


def run(*a, **kw):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True, **kw)
    if r.returncode:
        raise AssertionError('%s\n%s%s' % (' '.join(map(str, a)), r.stdout, r.stderr))
    return r


class OwnedSettleTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        os.makedirs(SCRATCH, exist_ok=True)
        cls.dir = d = Path(tempfile.mkdtemp(prefix='owned_settle_', dir=SCRATCH))
        cls.addClassCleanup(cls.cleanup)
        b = d / 'build'
        (d / 'layout.py').write_text(LAYOUT)
        run(sys.executable, 'layout.py', b, cwd=d)
        run(sys.executable, RN / 'assets.py', b, '--supersample')
        cls.inc = ['-I%s' % p for p in (ROOT / 'sdk' / 'runtime', b, ROOT / 'sdk' / 'desktop', RN)]
        cc = lambda src, out, *flags: run('cc', '-std=gnu11', '-O2', *flags, *cls.inc, *DEFS, '-c', src, '-o', d / out)
        # the driver presses buttons itself
        cc(ROOT / 'sdk' / 'desktop' / 'phone.c', 'phone.o', '-Wall', '-Dphone_pad_state=phone_pad_state_desktop')
        client = RN / 'client.c'
        cc(client, 'client_provider.o', *WARN, '-Wno-unused-function', '-DRN_SETTLE', PROVIDER)
        cc(client, 'client_none.o', *WARN, '-Wno-unused-function', '-DRN_SETTLE')
        cc(ROOT / 'tests' / 'owned_settle_provider.c', 'provider.o', *WARN)
        cls.link = [d / 'phone.o', d / 'provider.o', '-Wl,--wrap=rn_snapshot_square', '-pthread']

    @classmethod
    def cleanup(cls):
        if KEEP:
            print('kept', cls.dir, file=sys.stderr)
        else:
            shutil.rmtree(cls.dir, ignore_errors=True)

    def driver(self, obj, mode, *args):
        exe = self.dir / ('settle_%s_%s' % (obj.stem, mode))
        run('c++', obj, self.dir / ('client_%s.o' % mode), *self.link, *getattr(self, 'extra_libs', []), '-o', exe)
        r = subprocess.run([str(exe), mode, *map(str, args)], capture_output=True, text=True, timeout=600)
        print(r.stdout, end='', file=sys.stderr)
        self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        self.assertNotIn('FAIL', r.stderr)
        return r.stdout

    def test_off_by_default(self):
        """Without RN_SETTLE the client compiles exactly as before: no settle, owned or snapshot code."""
        r = run('cc', '-std=gnu11', '-E', '-P', *self.inc, *DEFS, RN / 'client.c')
        for word in ('settle', 'owned', 'rn_snapshot_square', 'TXT_FRUITBASKET', 'INT_OWNED_READY'):
            self.assertNotIn(word, r.stdout)
        src = (RN / 'runtime.cpp').read_text()
        at = src.index('rn_snapshot_square')
        self.assertLess(src.rindex('#ifdef RN_SETTLE', 0, at), at)
        self.assertGreater(src.index('#endif', at), at)
        mk = (RN / 'app.mk').read_text()
        self.assertIn('ifneq ($(RN_SETTLE),)', mk)

    def test_fixture_runtime(self):
        drv = self.dir / 'fixture.o'
        run('c++', '-std=c++20', '-O2', *WARN, *self.inc, *DEFS, '-DOWNED_SETTLE_STUB', '-c',
            ROOT / 'tests' / 'owned_settle_test.cpp', '-o', drv)
        fx = os.environ.get('OWNED_SETTLE_FIXTURES')
        frames = [Path(fx) / n for n in ('threads.bc7', 'messages.bc7', 'pairing.bc7')] if fx else []
        for f in frames:
            self.assertEqual(f.stat().st_size, 512 * 1024, f)
        out = self.driver(drv, 'provider', *(frames or ['-'] * 3))
        self.assertIn('failures 0', out)
        self.assertIn('0 stale squares', out)
        out = self.driver(drv, 'none')
        self.assertIn('no provider: 0 snapshot squares encoded, 0 provider calls, ready bits ever 00', out)

    def test_real_runtime(self):
        if not REAL:
            self.skipTest('--no-real')
        if not (RNPS5 / 'build' / 'host' / 'lib' / 'libhermesvmlean_a.a').exists() or not shutil.which('node'):
            self.skipTest('no host Hermes build at %s' % RNPS5)
        d, b = self.dir, self.dir / 'build'
        (d / 'Makefile').write_text('APP := rnsettle\nENTRY := %s\ninclude %s\n'
                                    % (ROOT / 'examples' / 'rnnotes' / 'App.jsx', RN / 'app.mk'))
        run('make', '-s', 'RNPS5=%s' % RNPS5, 'B=%s' % b, b / 'bytecode.h', b / 'yoga-host.a', cwd=d)
        hermes = RNPS5 / 'src' / 'hermes'
        drv = d / 'real.o'
        run('c++', '-std=c++20', '-O2', '-DNDEBUG', '-Wall', *self.inc, *DEFS,
            '-I%s' % (RNPS5 / 'codegen' / 'node_modules' / 'react-native' / 'ReactCommon' / 'yoga'),
            '-I%s' % (hermes / 'API'), '-I%s' % (hermes / 'API' / 'jsi'), '-I%s' % (hermes / 'public'),
            '-isystem', hermes / 'benchmarks' / 'lib' / 'libgui' / 'stb',
            '-I%s' % (RNPS5 / 't3tls' / 'host' / 'include'),
            '-DRN_TEST', '-DRN_SETTLE', '-DRN_TEST_DRIVER="%s"' % (ROOT / 'tests' / 'owned_settle_test.cpp'),
            '-c', RN / 'runtime.cpp', '-o', drv)
        boost = list((RNPS5 / 'build' / 'host' / 'external' / 'boost').glob('*/libs/context/libboost_context.a'))
        self.extra_libs = [b / 'yoga-host.a', RNPS5 / 'build' / 'host' / 'lib' / 'libhermesvmlean_a.a',
                           RNPS5 / 'build' / 'host' / 'jsi' / 'libjsi.a', *boost, '-licui18n', '-licuuc', '-licudata',
                           '-L%s' % (RNPS5 / 't3tls' / 'host' / 'library'), '-lmbedtls', '-lmbedx509', '-lmbedcrypto']
        out = self.driver(drv, 'provider')
        self.assertIn('failures 0', out)
        out = self.driver(drv, 'none')
        self.assertIn('no provider: 0 snapshot squares encoded, 0 provider calls, ready bits ever 00', out)


if __name__ == '__main__':
    args = sys.argv[1:]
    KEEP, REAL = '--keep' in args, '--no-real' not in args
    unittest.main(argv=[sys.argv[0]] + [a for a in args if a not in ('--keep', '--no-real')])
