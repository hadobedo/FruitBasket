#!/usr/bin/env python3
"""Owned portrait snapshots wired into the SDK client (sdk/runtime/client.c + phone_owned.h, -DFB_OWNED_PORTRAIT).

1. Without FB_OWNED_PORTRAIT, client.c preprocesses to exactly what it was without the owned blocks (defaults unchanged)
   and has no phone_owned_* symbols.
2. tests/owned_client_link_test.c runs the real client.c main loop against a fake phoned (owned_surface_host.h and a
   byte-checking provider) over UDP on 127.0.0.1, in three builds: owned (the whole phone_owned.h story), old (a host
   without PH_CAP_OWNED) and default (as shipped). Plain, then with ASan + UBSan when clang has them.
3. With the PS5 payload SDK: client.c compiles for the console both ways.
Run from the repo root: python3 tests/owned_client_link_test.py (clang, numpy, Pillow)"""
import os, re, shutil, socket, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk' / 'runtime'
TESTS = ROOT / 'tests'
LAYOUT = '''import sys
sys.path.insert(0, %r)
from phonekit import App, look
from phonekit.ui import *
app = App(name='Owned Link', slug='ownlink', glyph='APP_ICON_AI_ASSISTANT_SMALL', version='0.1', **look.app_args())
look.use(app, {0: 'Owned Link'})
@app.variant
def variant(on):
    pass
@app.screen
def screen():
    return stack('STACK_Own', [label('TXT_Own', 'Owned', 'WIDGET_HEADER_TEXT', LP())], LP(), padding=0)
if __name__ == '__main__':
    app.main()
''' % str(ROOT / 'sdk' / 'layout')


def strip_owned(src):
    """client.c without its #ifdef FB_OWNED_PORTRAIT ... #endif blocks (none nest an #if)."""
    out, skip = [], False
    for line in src.splitlines(keepends=True):
        if line.strip() == '#ifdef FB_OWNED_PORTRAIT':
            skip = True
            continue
        if skip:
            assert not re.match(r'\s*#\s*if', line), 'a nested #if in an owned block: ' + line
            if line.strip() == '#endif':
                skip = False
            continue
        out.append(line)
    assert not skip
    return ''.join(out)


def tokens(text):
    return re.sub(r'\s+', ' ', '\n'.join(l for l in text.splitlines() if not l.startswith('#'))).replace(' ;', ';')


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def main():
    src = (RT / 'client.c').read_text()
    with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
        out = Path(temp)
        gen = out / 'gen'
        (out / 'layout.py').write_text(LAYOUT)
        subprocess.run([sys.executable, str(out / 'layout.py'), str(gen)], check=True, stdout=subprocess.DEVNULL)
        assert 'APP_HAS_VARIANT 1' in (gen / 'screen.h').read_text(), 'the test layout needs a variant'
        inc = ['-I' + str(RT), '-I' + str(gen)]

        # 1. defaults unchanged
        (out / 'stripped.c').write_text(strip_owned(src))
        pp = lambda f: subprocess.run(['clang', '-E', '-P', '-std=gnu11', *inc, str(f)], check=True, capture_output=True, text=True).stdout
        assert tokens(pp(RT / 'client.c')) == tokens(pp(out / 'stripped.c')), 'client.c without FB_OWNED_PORTRAIT changed'
        assert not re.search(r'phone_owned|\bows_|g_own\b', pp(RT / 'client.c')), 'owned code in the default build'
        assert src.count('#ifdef FB_OWNED_PORTRAIT') >= 8

        # 2. the real client against a fake phoned
        port = free_port()
        cflags = ['-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function',
                  '-Wno-sign-compare', '-Wno-missing-field-initializers', '-DPH_PORT=%d' % port, *inc]
        san_ok = subprocess.run(['clang', '-fsanitize=address,undefined', '-x', 'c', '-', '-o', str(out / 'probe')],
                                input='int main(void){return 0;}', text=True, capture_output=True).returncode == 0
        builds = [('owned', ['-DFB_OWNED_PORTRAIT']), ('old', ['-DFB_OWNED_PORTRAIT']), ('default', [])]
        for san in ([], ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']) if san_ok else ([],):
            for mode, defs in builds:
                exe = out / ('%s%s' % (mode, '-san' if san else ''))
                client_o = out / (exe.name + '-client.o')
                subprocess.run(['clang', *cflags, *defs, *san, '-Werror', '-include', str(TESTS / 'owned_client_link_shim.h'),
                                '-c', str(RT / 'client.c'), '-o', str(client_o)], check=True)
                if mode == 'default':
                    syms = subprocess.run(['nm', str(client_o)], check=True, capture_output=True, text=True).stdout
                    assert 'phone_owned' not in syms and 'ows_' not in syms, 'owned symbols in the default build'
                subprocess.run(['clang', *cflags, *defs, *san, '-Werror', str(TESTS / 'owned_client_link_test.c'),
                                str(client_o), '-o', str(exe), '-pthread'], check=True)
                data = out / ('root-' + exe.name)
                data.mkdir()
                r = subprocess.run([str(exe), mode, str(data)], capture_output=True, text=True, timeout=60)
                log = data / 'data/fruitbasket/apps/ownlink/ownlink.log'
                if r.returncode:
                    sys.stderr.write(r.stdout + r.stderr)
                    if log.exists():
                        sys.stderr.write('---- client log\n' + log.read_text()[-4000:])
                    raise SystemExit('owned_client_link: %s%s failed' % (mode, ' (sanitizers)' if san else ''))
                print(r.stdout.strip() + (' [asan+ubsan]' if san else ''))
        if not san_ok:
            print('owned_client_link: no sanitizers here, skipped')

        # 3. the console build, both ways
        sdk = os.environ.get('PS5_PAYLOAD_SDK') or next((p for p in (Path.home() / '.local/opt/ps5-payload-sdk', Path('/opt/ps5-payload-sdk'))
                                                         if p.exists()), None)
        cc = Path(sdk) / 'bin' / 'prospero-clang' if sdk else None
        if cc and cc.exists():
            for defs in ([], ['-DFB_OWNED_PORTRAIT']):
                subprocess.run([str(cc), '-target', 'x86_64-sie-ps5', '-O2', '-Wall', '-Werror', '-Wno-unused-function', *inc, *defs,
                                '-c', str(RT / 'client.c'), '-o', str(out / 'ps5.o')], check=True)
            print('owned_client_link: PS5 compile ok (default and FB_OWNED_PORTRAIT)')
        else:
            print('owned_client_link: no PS5 payload SDK, console compile skipped')
    print('owned_client_link: ok')


if __name__ == '__main__':
    main()
