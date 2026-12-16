#!/usr/bin/env python3
"""RN_SETTLE through the SDK's owned snapshot transfer (sdk/react-native/owned_link.h over phone_owned.h).

1. Defaults: sdk/react-native/client.c without RN_SETTLE has none of it; RN_SETTLE without FB_OWNED_PORTRAIT (and no
   RN_SETTLE_PROVIDER) has no owned_link and no phone_owned calls. struct owned_provider is unchanged (providers
   written before owned_link.h still compile warning-free: tests/owned_settle_provider.c).
2. tests/owned_rn_link_test.c: the real client.c + settle.h + owned.h + owned_link.h on the desktop SDK, phone_owned.h
   answered by the real owned_surface_client.h and owned_surface_host.h in one process (no sockets). Two hosts:
   "owned" (PH_CAP_OWNED: idle, input, updates, a cancel in flight, a loss, a refusal, a close, the cap going away)
   and "old" (no cap: no snapshot work at all, live 384 x 640 pictures). Plain, then ASan + UBSan when clang has them.
   Also checks the app's log lines for the switch and the fallback.
3. client.c with RN_SETTLE + FB_OWNED_PORTRAIT compiles against the real sdk/runtime/phone_owned.h (desktop, and for
   the console with the PS5 payload SDK).
Run from the repo root: python3 tests/owned_rn_link_test.py (cc/clang, Pillow)"""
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
app = App('RN Link', 'rnlink', 'APP_ICON_AI_ASSISTANT_SMALL', header=False, **look.app_args())
screen(app, high_resolution=True, owned=True)
app.main()
''' % str(ROOT / 'sdk' / 'layout')
DEFS = ['-DPHONE_LIVE_PAGE=0', '-DPHONE_LIVE_PAD=1', '-DPHONE_LIVE_TILES=1', '-DPHONE_JOB_STACK_BYTES=2097152']
WARN = ['-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function', '-Werror']


def run(*a, **kw):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit('%s\n%s%s' % (' '.join(map(str, a)), r.stdout, r.stderr))
    return r


def main():
    cc = shutil.which('clang') or 'cc'
    with tempfile.TemporaryDirectory(prefix='owned_rn_link_') as temp:   # (tempfile honours $TMPDIR)
        d = Path(temp)
        b = d / 'build'
        (d / 'layout.py').write_text(LAYOUT)
        run(sys.executable, 'layout.py', b, cwd=d)
        inc = ['-I%s' % p for p in (RT, b, ROOT / 'sdk' / 'desktop', RN)]
        client = RN / 'client.c'

        # 1. defaults
        pp = lambda *f: run(cc, '-std=gnu11', '-E', '-P', *inc, *DEFS, *f, client).stdout
        plain = pp()
        for word in ('settle', 'owned', 'phone_owned', 'rn_link'):
            assert word not in plain, 'without RN_SETTLE: ' + word
        settle_only = pp('-DRN_SETTLE')
        assert 'owned_link' not in settle_only and 'phone_owned' not in settle_only, 'RN_SETTLE alone: owned_link'
        assert 'phone_owned_submit' in pp('-DRN_SETTLE', '-DFB_OWNED_PORTRAIT'), 'FB_OWNED_PORTRAIT: owned_link_phone'
        run(cc, '-std=gnu11', '-fsyntax-only', *WARN, *inc, *DEFS, TESTS / 'owned_settle_provider.c')
        print('owned_rn_link: defaults ok')

        # 2. the desktop run
        san_ok = run(cc, '-fsanitize=address,undefined', '-x', 'c', '-', '-o', d / 'probe',
                     input='int main(void){return 0;}') if cc.endswith('clang') else None
        sans = [[]] + ([['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']] if san_ok else [])
        provider = '-DRN_SETTLE_PROVIDER="%s"' % (TESTS / 'owned_rn_link_provider.h')
        for san in sans:
            tag = '-san' if san else ''
            o = lambda src, out, *flags: run(cc, '-std=gnu11', '-O1', '-g', *san, *flags, *inc, *DEFS, '-c', src,
                                             '-o', d / (out + tag + '.o'))
            o(ROOT / 'sdk' / 'desktop' / 'phone.c', 'phone', '-Wall', '-Dphone_pad_state=phone_pad_state_desktop')
            o(client, 'client', *WARN, '-DRN_SETTLE', provider)
            o(TESTS / 'owned_rn_link_test.c', 'driver', *WARN, '-Wno-sign-compare', '-Wno-missing-field-initializers')
            exe = d / ('owned_rn_link' + tag)
            run(cc, *san, d / ('phone%s.o' % tag), d / ('client%s.o' % tag), d / ('driver%s.o' % tag), '-pthread', '-o', exe)
            for mode in ('owned', 'old'):
                r = subprocess.run([str(exe), mode], capture_output=True, text=True, timeout=600)
                out = r.stdout + r.stderr
                if r.returncode or 'FAIL' in r.stderr or 'failures 0' not in r.stdout:
                    sys.stderr.write(out[-6000:])
                    raise SystemExit('owned_rn_link: %s%s failed' % (mode, ' (sanitizers)' if san else ''))
                logs = [l for l in r.stderr.splitlines() if 'owned:' in l]
                if mode == 'owned':
                    for want in ('owned: the host takes snapshots', 'owned: snapshot 1 sent (512 x 1024',
                                 'owned: showing 512 x 1024', 'owned: back to 384 x 640 (input)',
                                 'owned: back to 384 x 640 (new picture)', 'owned: back to 384 x 640 (lost by the host)',
                                 'owned: back to 384 x 640 (closed)', 'ended (why 0, code 4)',
                                 'owned: no snapshots from here'):
                        assert any(want in l for l in logs), 'no log line: ' + want + '\n' + '\n'.join(logs)
                else:
                    assert any('owned: no snapshots from here' in l for l in logs), '\n'.join(logs)
                    assert not any('showing 512' in l or 'sent' in l for l in logs), '\n'.join(logs)
                print('\n'.join(l for l in r.stdout.splitlines() if l) + (' [asan+ubsan]' if san else ''))
        if not san_ok:
            print('owned_rn_link: no sanitizers here, skipped')

        # 3. against the real phone_owned.h, desktop and console
        run(cc, '-std=gnu11', '-fsyntax-only', *WARN, *inc, *DEFS, '-DRN_SETTLE', '-DFB_OWNED_PORTRAIT', client)
        sdk = os.environ.get('PS5_PAYLOAD_SDK') or next((p for p in (Path.home() / '.local/opt/ps5-payload-sdk',
                                                                     Path('/opt/ps5-payload-sdk')) if p.exists()), None)
        pcc = Path(sdk) / 'bin' / 'prospero-clang' if sdk else None
        if pcc and pcc.exists():
            psinc = ['-I%s' % p for p in (RT, b, RN)]
            for defs in ([], ['-DRN_SETTLE'], ['-DRN_SETTLE', '-DFB_OWNED_PORTRAIT']):
                run(pcc, '-target', 'x86_64-sie-ps5', '-O2', '-Wall', '-Werror', '-Wno-unused-function', *psinc, *DEFS,
                    *defs, '-c', client, '-o', d / 'ps5.o')
            print('owned_rn_link: PS5 compile ok (default, RN_SETTLE, RN_SETTLE + FB_OWNED_PORTRAIT)')
        else:
            print('owned_rn_link: no PS5 payload SDK, console compile skipped')
    print('owned_rn_link: ok')


if __name__ == '__main__':
    main()
