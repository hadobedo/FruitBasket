#!/usr/bin/env python3
"""Controller input for React Native apps (sdk/react-native/input.h, keys.h, client.c, runtime.cpp, mount.js).

1. tests/rn_input_test.c: input.h and keys.h alone and through the real sdk/runtime/pad_input.h: every button's key,
   opt-in and default mapping agree, held buttons give one key, Up / Down repeat and go fast, presses that arrive
   together queue, gaps in the samples and the keyboard add no presses.
2. tests/rn_input_client_test.c: the real client.c on the desktop SDK, phoned-like samples through pad_input.h, a
   logging rn_render that can stall, and frameSoon: the frame after a Loading one comes on the next tick, not after
   the idle wait. Without and with RN_PAGING. Plain, then ASan + UBSan when clang has them.
3. The JS and C++ ends agree: runtime.cpp maps keys for the app before frame(), mount.js activates the selected
   Pressable on Cross, and on Right unless padCross alone is set, and declares padButtons and padCross; with an adapter
   the keyboard opens on that same key; and the T3 adapter (if its checkout is next to this one) treats Cross like Right.
4. With the RN toolchain (RNPS5, sdk/react-native/README.md): tests/rn_input_app through the real runtime.cpp and
   mount.js. By default Cross works as Right (the selected Pressable, else onButton('right')) and Square changes
   nothing; with padButtons the app gets 'cross' and 'square', and Cross and Right still run the selected Pressable;
   with padCross alone the app gets 'cross', Square still changes nothing, Cross runs the selected Pressable once and
   Right skips it and reaches onButton as 'right'; with both, padButtons wins.
Run from the repo root: python3 tests/rn_input_test.py (cc/clang, Pillow)"""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk' / 'runtime'
RN = ROOT / 'sdk' / 'react-native'
TESTS = ROOT / 'tests'
LAYOUT = '''import sys
sys.path.insert(0, %r)
from phonekit import App, look
from phonekit.portrait import screen
app = App('RN Input', 'rninput', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, **look.app_args())
screen(app, high_resolution=True)
app.main()
''' % str(ROOT / 'sdk' / 'layout')
DEFS = ['-DPHONE_LIVE_PAGE=0', '-DPHONE_LIVE_PAD=1', '-DPHONE_LIVE_TILES=1', '-DPHONE_JOB_STACK_BYTES=2097152']
WARN = ['-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function', '-Werror']


def run(*a, **kw):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit('%s\n%s%s' % (' '.join(map(str, a)), r.stdout[-6000:], r.stderr[-6000:]))
    return r


def sources():
    runtime = (RN / 'runtime.cpp').read_text()
    body = runtime[runtime.index('int render(const char *key'):]
    assert body.index('rn_app_key(key') < body.index('frame.call('), 'runtime.cpp maps the key before frame()'
    assert 'if (strcmp(key, "cross") && (pad == RN_PAD_CROSS || strcmp(key, "right")))' in body, \
        'the keyboard opens on Cross, and on Right unless padCross'
    mount = (RN / 'mount.js').read_text()
    assert re.search(r'^var padButtons = false;', mount, re.M), 'mount.js declares padButtons'
    assert re.search(r'^var padCross = false;', mount, re.M), 'mount.js declares padCross'
    assert re.search(r'int pad = opted\("padButtons"\) \? RN_PAD_ALL\s*: opted\("padCross"\) \? RN_PAD_CROSS', body), \
        'runtime.cpp: padButtons, else padCross'
    assert "const crossOnly = padCross===true && padButtons!==true;" in mount, 'padButtons wins over padCross'
    assert "(key==='cross'||key==='right'&&!crossOnly) && focusedAction(tree)" in mount, \
        'Cross activates the selected Pressable, Right too unless padCross alone'
    client = (RN / 'client.c').read_text()
    assert 'PHONE_PAD_' not in client, 'client.c leaves the buttons to input.h'
    keys = (RN / 'keys.h').read_text()
    raw = re.search(r'rn_raw_keys\[\] = \{([^}]*)\}', keys).group(1)
    for k in re.findall(r'"(\w+)"', raw):
        assert '"%s"' % k in (RN / 'input.h').read_text(), k
    adapter = ROOT.parent / 'T3Code-FruitBasket' / 'adapter.h'
    if adapter.exists():
        assert 'key == "right" || key == "cross"' in adapter.read_text(), 'the T3 adapter: Cross like Right'
    print('rn_input: sources agree' + ('' if adapter.exists() else ' (no T3 checkout)'))


def js(d):
    rnps5 = Path(os.environ.get('RNPS5') or Path(os.environ.get('TMPDIR') or Path.home() / '.cache' / 'tmp') / 'rnps5')
    if not (rnps5 / 'build' / 'host' / 'bin' / 'hermesc').exists():
        print('rn_input: no RN toolchain at %s, skipping the JS run' % rnps5)
        return
    b = d / 'app'
    run('make', '-C', TESTS / 'rn_input_app', 'B=%s' % b, 'RNPS5=%s' % rnps5, b / 'rn-test')

    def keys(*k):
        out = run(b / 'rn-test', *k, cwd=d, timeout=120).stdout.split()
        return [(out[i + 1], out[i + 2]) for i in range(0, len(out), 3)]
    opened, right = keys('open', 'right')
    _, cross, square = keys('open', 'cross', 'square')
    assert cross == right, 'by default Cross reaches onButton as Right'
    assert square == ('2', right[1]), 'by default Square changes nothing'
    pressed = keys('open', 'down', 'right')[-1]
    assert keys('open', 'down', 'cross')[-1] == pressed != keys('open', 'down')[-1], 'Cross runs the selected Pressable'
    _, raw, raw_cross = keys('open', 'up', 'cross')
    _, _, raw_square = keys('open', 'up', 'square')
    assert raw_cross[0] == raw_square[0] == '0' and len({raw[1], raw_cross[1], raw_square[1], right[1]}) == 4, \
        'with padButtons the app gets cross and square as their own keys'
    assert keys('open', 'up', 'down', 'cross')[-1] == pressed, 'with padButtons Cross still runs the selected Pressable'
    _, alone, alone_cross = keys('open', 'left', 'cross')
    alone_square = keys('open', 'left', 'square')[-1]
    assert alone_cross[0] == '0' and alone_cross[1] == raw_cross[1], 'with padCross the app gets cross'
    assert alone_square == ('2', alone[1]), 'with padCross Square still changes nothing'
    assert keys('open', 'up', 'down', 'right')[-1] == pressed, 'with padButtons Right still runs the selected Pressable'
    assert keys('open', 'left', 'down', 'cross')[-1] == pressed, 'with padCross Cross runs the selected Pressable once'
    _, _, selected, moved, again = keys('open', 'left', 'down', 'right', 'right')
    assert moved[0] == '0' and moved[1] not in (selected[1], pressed[1]), \
        'with padCross Right reaches onButton as right, not the selected Pressable'
    assert again[0] == '2', 'with padCross a second Right still leaves the selected Pressable alone'
    assert keys('open', 'left', 'down', 'right', 'cross')[-1][1] not in (moved[1], pressed[1]), \
        'with padCross Cross after Right still runs the selected Pressable'
    assert keys('open', 'up', 'left', 'down', 'right')[-1] == pressed, 'with padButtons and padCross, padButtons wins'
    assert keys('open', 'left', 'left', 'down', 'right')[-1] == pressed, 'padCross switched off: Right runs it again'
    print('rn_input: JS run passed')


def main():
    sources()
    cc = shutil.which('clang') or 'cc'
    with tempfile.TemporaryDirectory(prefix='rn_input_') as temp:   # (tempfile honours $TMPDIR)
        d = Path(temp)
        b = d / 'build'
        (d / 'layout.py').write_text(LAYOUT)
        run(sys.executable, 'layout.py', b, cwd=d)
        inc = ['-I%s' % p for p in (RT, b, ROOT / 'sdk' / 'desktop', RN)]
        san_ok = cc.endswith('clang') and subprocess.run(
            [cc, '-fsanitize=address,undefined', '-x', 'c', '-', '-o', d / 'probe'], input='int main(void){return 0;}',
            capture_output=True, text=True).returncode == 0
        sans = [[]] + ([['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']] if san_ok else [])
        for san in sans:
            tag = '-san' if san else ''
            exe = d / ('rn_input' + tag)
            run(cc, '-std=gnu11', '-O1', '-g', *san, *WARN, *inc, TESTS / 'rn_input_test.c', '-o', exe)
            out = run(exe, timeout=120).stdout
            assert 'failures 0' in out, out
            if not san:
                sys.stdout.write(out)
            for paging in ([], ['-DRN_PAGING']):
                o = lambda src, name, *flags: run(cc, '-std=gnu11', '-O1', '-g', *san, *flags, *inc, *DEFS, *paging,
                                                  '-c', src, '-o', d / (name + tag + '.o'))
                o(ROOT / 'sdk' / 'desktop' / 'phone.c', 'phone', '-Wall', '-Dphone_pad_state=phone_pad_state_desktop')
                o(RN / 'client.c', 'client', *WARN)
                o(TESTS / 'rn_input_client_test.c', 'driver', *WARN)
                exe = d / ('rn_input_client' + tag)
                run(cc, *san, *[d / (n + tag + '.o') for n in ('phone', 'client', 'driver')], '-pthread', '-o', exe)
                r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
                if r.returncode or 'failures 0' not in r.stdout:
                    raise SystemExit('rn_input_client%s%s failed\n%s%s' % (tag, ' (RN_PAGING)' if paging else '',
                                                                          r.stdout[-6000:], r.stderr[-6000:]))
                if not san:
                    sys.stdout.write(('-- RN_PAGING\n' if paging else '-- default\n') + r.stdout)
        js(d)
        print('rn_input: passed' + (' (also with ASan + UBSan)' if len(sans) > 1 else ''))


if __name__ == '__main__':
    main()
