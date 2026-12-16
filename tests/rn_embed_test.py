#!/usr/bin/env python3
"""React Native on a page of a C app (sdk/react-native/embed.h, client.c RN_EMBED, phonekit.portrait.page), no Hermes.

1. tests/rn_embed_client_test.c: the real client.c on the desktop SDK with a two-page layout (page 1 React Native),
   stand-ins for runtime.cpp: no renders on the C page, the first render sees the app's state, a state change renders
   at once, messages from one frame arrive in order on the main loop, leaving the page clears the live slot, coming
   back opens with the current state. Plain, then ASan + UBSan when clang has them.
2. runtime.cpp and mount.js agree on the globals (nativeState, nativeOutbox) and standalone apps stay untouched.
apps/hello (make -C apps/hello HYBRID=1 test) runs the whole thing with Hermes.
Run from the repo root: python3 tests/rn_embed_test.py (cc/clang, Pillow)"""
import shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT, RN, TESTS = ROOT / 'sdk' / 'runtime', ROOT / 'sdk' / 'react-native', ROOT / 'tests'
LAYOUT = '''import sys
sys.path.insert(0, %r)
from phonekit import App, look, portrait
from phonekit.ui import label, LP
app = App('RN Embed', 'rnembed', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, tab_hotkey=2, **look.app_args())
portrait.page(app, 1)
@app.screen
def home(): return label('TXT_Hi', 'C page', 'WIDGET_HEADER_TEXT', LP())
app.main()
''' % str(ROOT / 'sdk' / 'layout')
DEFS = ['-DRN_EMBED', '-DPHONE_LIVE_PAGE=1', '-DPHONE_LIVE_PAD=1', '-DPHONE_LIVE_TILES=1', '-DPHONE_JOB_STACK_BYTES=2097152']
WARN = ['-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function', '-Werror']


def run(*a, **kw):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit('%s\n%s%s' % (' '.join(map(str, a)), r.stdout[-6000:], r.stderr[-6000:]))
    return r


def sources():
    runtime, mount = (RN / 'runtime.cpp').read_text(), (RN / 'mount.js').read_text()
    for name in ('nativeState', 'nativeOutbox'):
        assert '"%s"' % name in runtime and name in mount, name
    assert 'var nativeOutbox' in mount, 'mount.js declares nativeOutbox as a global'
    body = runtime[runtime.index('int render(const char *key'):]
    assert body.index('hostOut(rt);') < body.index('strictEquals(rt, previous, list)'), \
        'messages are read before the unchanged-frame return'
    assert 'if (hosted)' in runtime and 'if (!hosted)' in runtime, 'standalone apps (no rn_host_state) set no globals'


def main():
    sources()
    cc = shutil.which('clang') or 'cc'
    with tempfile.TemporaryDirectory(prefix='rn_embed_') as temp:   # (tempfile honours $TMPDIR)
        d = Path(temp); b = d / 'build'
        (d / 'layout.py').write_text(LAYOUT)
        run(sys.executable, 'layout.py', b, cwd=d)
        gen = (b / 'app_gen.h').read_text()
        assert '#define PIC_CANVAS 0' in gen and '#define APP_SINGLE 1' in gen, 'slot 0 is the live picture'
        inc = ['-I%s' % p for p in (RT, b, ROOT / 'sdk' / 'desktop', RN)]
        san_ok = cc.endswith('clang') and subprocess.run(
            [cc, '-fsanitize=address,undefined', '-x', 'c', '-', '-o', d / 'probe'], input='int main(void){return 0;}',
            capture_output=True, text=True).returncode == 0
        for san in [[]] + ([['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']] if san_ok else []):
            tag = '-san' if san else ''
            objs = []
            for src, name, flags in ((ROOT / 'sdk' / 'desktop' / 'phone.c', 'phone', ['-Wall']), (RN / 'client.c', 'client', WARN),
                                     (TESTS / 'rn_embed_client_test.c', 'driver', WARN)):
                objs.append(d / (name + tag + '.o'))
                run(cc, '-std=gnu11', '-O1', '-g', *san, *flags, *inc, *DEFS, '-c', src, '-o', objs[-1])
            exe = d / ('rn_embed' + tag)
            run(cc, *san, *objs, '-pthread', '-o', exe)
            out = run(exe, timeout=120).stdout
            assert 'failures 0' in out, out
            if not san: sys.stdout.write(out)
        print('rn_embed: passed' + (' (also with ASan + UBSan)' if san_ok else ''))


if __name__ == '__main__':
    main()
