#!/usr/bin/env python3
"""Opt-in Circle for React Native apps (phonekit.portrait.screen(app, circle=True), sdk/react-native/circle.h).

1. The layout: with circle=True page 0's back (Circle leaves the app) is bound to INT_CIRCLE_APP == 0, without it to
   the page as before. circle_int() refuses apps with more than one page.
2. tests/rn_circle_client_test.c: the real client.c on the desktop SDK with a modelled game (it leaves the app on a
   Circle press while that int is 0): Circle at the top leaves, inside it goes back one step, a held Circle goes back
   once and never leaves, a press right after opening a screen never does both, a slow render keeps the press, a stuck
   or failed render, a hidden app and an app that never sets circleBack all leave Circle to the game. Plain, then ASan +
   UBSan when clang has them.
3. The sources agree: runtime.cpp reads circleBack after the frame, mount.js declares it, input.h keeps Circle off
   unless asked.
Run from the repo root: python3 tests/rn_circle_test.py (cc/clang, Pillow)"""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk' / 'runtime'
RN = ROOT / 'sdk' / 'react-native'
TESTS = ROOT / 'tests'
LAYOUT = '''import sys
sys.path.insert(0, %r)
from phonekit import App, look
from phonekit.portrait import screen
app = App('RN Circle', 'rncircle', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, **look.app_args())
screen(app, high_resolution=True%%s)
%%s
app.main()
''' % str(ROOT / 'sdk' / 'layout')
DEFS = ['-DPHONE_LIVE_PAGE=0', '-DPHONE_LIVE_PAD=1', '-DPHONE_LIVE_TILES=1', '-DPHONE_JOB_STACK_BYTES=2097152']
WARN = ['-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function', '-Werror']


def run(*a, **kw):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit('%s\n%s%s' % (' '.join(map(str, a)), r.stdout[-6000:], r.stderr[-6000:]))
    return r


def back_binding(build):
    sys.path.insert(0, str(ROOT / 'sdk' / 'layout'))
    from phonekit.app import parse, find, kid, kids, text
    _, t = parse((build / 'rbf' / 'screen.rbf').read_bytes())
    items = find(t, lambda n: n[1] == 'Item' and kids(n, 'MemberPath') and
                 text(kid(kid(n, 'MemberPath'), 'Path')) == 'BehaviorSet.Behaviors.back.Enabled')
    assert len(items) == 1, items
    return text(kid(kid(items[0], 'BindingSetup'), 'Path'))


def layout(d):
    sys.path.insert(0, str(ROOT / 'sdk' / 'layout'))
    from phonekit import ui
    for name, arg in (('plain', ''), ('circle', ', circle=True')):
        (d / name).mkdir()
        (d / name / 'layout.py').write_text(LAYOUT % (arg, ''))
        run(sys.executable, 'layout.py', 'build', cwd=d / name)
    gen = (d / 'circle' / 'build' / 'app_gen.h').read_text()
    slot = int(re.search(r'#define INT_CIRCLE_APP (\d+)', gen).group(1))
    assert 'INT_CIRCLE_APP' not in (d / 'plain' / 'build' / 'app_gen.h').read_text()
    assert back_binding(d / 'plain' / 'build') == ui.PAGE(), 'without circle=True: the page, as before'
    assert back_binding(d / 'circle' / 'build') == ui._int_path(slot), 'circle=True: INT_CIRCLE_APP'
    (d / 'pages').mkdir()
    (d / 'pages' / 'layout.py').write_text(LAYOUT % (', circle=True', '@app.page(1)\ndef other():\n    from phonekit import ui\n    return ui.label("X", "x")'))
    r = subprocess.run([sys.executable, 'layout.py', 'build'], cwd=d / 'pages', capture_output=True, text=True)
    assert r.returncode and 'circle_int() needs one page' in r.stderr, 'circle=True with two pages fails the build'
    print('rn_circle: layout binds page 0\'s back to INT_CIRCLE_APP (slot %d) only when asked' % slot)
    return d / 'circle' / 'build'


def sources():
    runtime = (RN / 'runtime.cpp').read_text()
    body = runtime[runtime.index('int render(const char *key'):]
    assert body.index('frame.call(') < body.index('"circleBack"') < body.index('root->paint'), \
        'runtime.cpp reads circleBack after the frame'
    assert re.search(r'^var circleBack = false;', (RN / 'mount.js').read_text(), re.M), 'mount.js declares circleBack'
    client = (RN / 'client.c').read_text()
    assert 'PHONE_PAD_' not in client, 'client.c leaves the buttons to input.h'
    assert all(c.strip().startswith('#') or 'circle' not in c.lower() or i in guarded(client)
               for i, c in enumerate(client.splitlines())), 'client.c: Circle only under INT_CIRCLE_APP'
    print('rn_circle: sources agree')


def guarded(src):
    out, depth = set(), 0
    for i, line in enumerate(src.splitlines()):
        s = line.strip()
        if s.startswith('#ifdef INT_CIRCLE_APP'): depth += 1
        elif depth and s.startswith('#if'): depth += 1
        elif depth and s.startswith('#endif'): depth -= 1
        elif depth: out.add(i)
    return out


def main():
    sources()
    cc = shutil.which('clang') or 'cc'
    with tempfile.TemporaryDirectory(prefix='rn_circle_') as temp:   # (tempfile honours $TMPDIR)
        d = Path(temp)
        b = layout(d)
        inc = ['-I%s' % p for p in (RT, b, ROOT / 'sdk' / 'desktop', RN)]
        san_ok = cc.endswith('clang') and subprocess.run(
            [cc, '-fsanitize=address,undefined', '-x', 'c', '-', '-o', d / 'probe'], input='int main(void){return 0;}',
            capture_output=True, text=True).returncode == 0
        sans = [[]] + ([['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']] if san_ok else [])
        for san in sans:
            tag = '-san' if san else ''
            for paging in ([], ['-DRN_PAGING']):
                o = lambda src, name, *flags: run(cc, '-std=gnu11', '-O1', '-g', *san, *flags, *inc, *DEFS, *paging,
                                                  '-c', src, '-o', d / (name + tag + '.o'))
                o(ROOT / 'sdk' / 'desktop' / 'phone.c', 'phone', '-Wall', '-Dphone_pad_state=phone_pad_state_desktop')
                o(RN / 'client.c', 'client', *WARN)
                o(TESTS / 'rn_circle_client_test.c', 'driver', *WARN)
                exe = d / ('rn_circle_client' + tag)
                run(cc, *san, *[d / (n + tag + '.o') for n in ('phone', 'client', 'driver')], '-pthread', '-o', exe)
                r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
                if r.returncode or 'failures 0' not in r.stdout:
                    raise SystemExit('rn_circle_client%s%s failed\n%s%s' % (tag, ' (RN_PAGING)' if paging else '',
                                                                           r.stdout[-6000:], r.stderr[-6000:]))
                if not san:
                    sys.stdout.write(('-- RN_PAGING\n' if paging else '-- default\n') + r.stdout)
        print('rn_circle: passed' + (' (also with ASan + UBSan)' if len(sans) > 1 else ''))


if __name__ == '__main__':
    main()
